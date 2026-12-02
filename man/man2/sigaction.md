# SIGACTION(2)

## NAME

sigaction, signal, sigreturn - set what a signal does

## SYNOPSIS

    #include <signal.h>

    struct sigaction { sighandler_t sa_handler; sigset_t sa_mask; int sa_flags; };
    int sigaction(int sig, struct sigaction *act, struct sigaction *old);
    sighandler_t signal(int sig, sighandler_t h);

    long _sigaction(long sig, long handler, long tramp);     /* the call, 35 */
    void __sigtramp(void);                                    /* TRAP 36 */

## DESCRIPTION

**sigaction** sets the action for the signal *sig* to
`act->sa_handler` and, when *old* is not null, stores the previous
action there. The action is one of

- `SIG_DFL` (0): the default. SIGCHLD, SIGCONT and SIGWINCH are
  ignored (SIGCONT still continues a stopped process, kill(2)); the
  stop signals SIGSTOP, SIGTSTP, SIGTTIN and SIGTTOU stop the process
  until a SIGCONT; every other signal ends the process, and SIGQUIT,
  SIGILL, SIGABRT, SIGFPE and SIGSEGV also leave a core file (when
  core dumps are on, see getrlimit(2));
- `SIG_IGN` (1): the signal is dropped when it is sent, and setting it
  discards the signal where it is already pending, blocked or not;
- a function `void handler(int sig)`, called with the signal's number.

With *act* null, sigaction only reads the action. `sa_mask` and
`sa_flags` are not used: *old* comes back with an empty mask and
`SA_RESTART`, which is how every handler behaves. SA_NOCLDSTOP is
accepted and not honored: a child that stops or continues sends
SIGCHLD as one that ends does.

**signal** sets the handler *h* and returns the previous one, or
`SIG_ERR`.

The handlers are shared by the threads of a process and kept by
fork(2). execve(2) sets every handler back to SIG_DFL and keeps the
signals that are ignored.

### How a handler runs

The kernel's call is `_sigaction(sig, handler, tramp)` (35). It
returns the old handler and records *tramp*, the address the handler
is to return to; libc passes `__sigtramp`.

A pending signal is acted on when the thread is about to return to
user mode. For a handler, the kernel saves the thread's registers on
its user stack, passes the signal number as the handler's argument
(on trivm in a word below the saved registers and in r1, on riscv64
in a0), points the return
address at the trampoline and jumps to the handler. With the
registers it saves the thread's signal mask. When the handler returns,
`__sigtramp` makes the sigreturn call (36), which restores the saved
registers and the mask, and so goes on where the signal came: a
change the handler made to the mask (sigprocmask(2)) ends with it. A
system call that was waiting when the signal came runs again from its
start (pause(2) and sigsuspend(2) return EINTR instead).

The handler runs with the mask as it was when the signal was taken;
the signal being handled is not added to it, so the same signal can
interrupt the handler. Only one signal is handled at
each return to user mode, lowest number first. A signal the thread
blocks (sigprocmask(2)) is left pending until it is unblocked.

## EXIT STATUS

sigaction returns 0, signal the previous handler; on failure -1 (or
SIG_ERR) and `errno`. sigreturn does not return to its caller.

### Errors

- **EINVAL**: *sig* is not between 1 and 31, or is SIGKILL or
  SIGSTOP, whose action cannot be changed or read.

If sigreturn finds the saved registers unreadable (the stack was
overwritten), the process is killed with SIGSEGV; so is a process
whose stack has no room for a handler's frame.

## STANDARDS

POSIX.1 in outline, with these differences: there is one handler type
(no `sa_sigaction` and no siginfo), `sa_mask` and `sa_flags` are
ignored (so SA_NOCLDSTOP, SA_NODEFER, SA_RESETHAND do nothing), the
signal being handled is not blocked during its handler (as if
SA_NODEFER were set: siglongjmp is longjmp here, and a program that
leaves a handler by it would keep the signal blocked), every handler
restarts the interrupted call as SA_RESTART would, and there is no
alternate signal stack. Reading an action with
a null *act* sets the default action for a moment and then sets the
old one back, so a signal that comes between the two calls gets the
default action.

## SEE ALSO

kill(2), sigprocmask(2), sigsuspend(2), waitpid(2), alarm(2), pause(2), execve(2), fork(2), getrlimit(2), kill(1), tdb(1)
