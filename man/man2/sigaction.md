# SIGACTION(2)

## NAME

sigaction, signal, sigreturn, sigsetjmp, siglongjmp - set what a signal does

## SYNOPSIS

    #include <signal.h>

    struct sigaction {
        sighandler_t sa_handler;            /* without SA_SIGINFO */
        sigset_t sa_mask;
        int sa_flags;
        void (*sa_sigaction)(int, siginfo_t *, void *);   /* with SA_SIGINFO */
    };
    int sigaction(int sig, struct sigaction *act, struct sigaction *old);
    sighandler_t signal(int sig, sighandler_t h);

    #include <setjmp.h>

    int sigsetjmp(sigjmp_buf env, int savemask);
    void siglongjmp(sigjmp_buf env, int val);

    long _sigaction2(long sig, long *act, long *old);   /* the call, 97 */
    void __sigtramp(void);                              /* sigreturn, 36 */

## DESCRIPTION

**sigaction** sets the action for the signal *sig* from *act* and,
when *old* is not null, stores the previous action there first. With
*act* null it only reads the action; nothing changes, even for a
moment. The handler is one of

- `SIG_DFL` (0): the default. SIGCHLD, SIGCONT and SIGWINCH are
  ignored (SIGCONT still continues a stopped process, kill(2)); the
  stop signals SIGSTOP, SIGTSTP, SIGTTIN and SIGTTOU stop the process
  until a SIGCONT; every other signal ends the process, and SIGQUIT,
  SIGILL, SIGABRT, SIGFPE and SIGSEGV also leave a core file (when
  core dumps are on, see getrlimit(2));
- `SIG_IGN` (1): the signal is dropped when it is sent, and setting it
  discards the signal where it is already pending, blocked or not;
- a function: `sa_handler(sig)`, or with SA_SIGINFO
  `sa_sigaction(sig, info, context)`.

While a handler runs, its own signal and the signals in `sa_mask` are
blocked as well as those the thread blocked already; when it returns,
the mask is as it was. `sa_flags` is any of

- **SA_RESTART**: a call that was waiting when the signal came is made
  again after the handler (see below); without it, the call fails with
  EINTR;
- **SA_NODEFER**: the signal is not blocked while its handler runs, so
  it can interrupt it;
- **SA_RESETHAND**: the action goes back to SIG_DFL (with no flags and
  an empty mask) as the handler is entered;
- **SA_SIGINFO**: the handler is `sa_sigaction`, and gets a
  `siginfo_t *` and a context, which is null;
- **SA_NOCLDSTOP** (SIGCHLD): a child that stops or continues sends no
  SIGCHLD; one that ends still does.

SIGKILL's and SIGSTOP's actions can be read and not set.

**signal** sets the handler *h* with SA_RESTART and an empty mask (as
BSD and glibc have it: the signal is blocked during its handler and
calls restart) and returns the previous handler, or `SIG_ERR`.

The actions are shared by the threads of a process and kept by
fork(2). execve(2) sets every action back to SIG_DFL with no flags and
an empty mask, and keeps the signals that are ignored.

### siginfo_t

    int si_signo, si_errno, si_code;
    pid_t si_pid;   uid_t si_uid;
    void *si_addr;  int si_status;
    long si_band;   union sigval si_value;

What each signal brings, by *si_code*:

- `SI_USER`: sent by kill(2) (and raise, killpg): `si_pid` and
  `si_uid` are the sender's process and real user;
- `SI_KERNEL`: from the kernel: an alarm or interval timer, a
  terminal (SIGINT, SIGHUP, SIGTTIN...), SIGPIPE;
- SIGCHLD: `CLD_EXITED` (`si_status` the exit status), `CLD_KILLED` or
  `CLD_DUMPED` (the signal), `CLD_STOPPED` (the stop signal),
  `CLD_CONTINUED` (SIGCONT); `si_pid` and `si_uid` are the child's;
- a fault: SIGSEGV with `SEGV_MAPERR` (nothing is mapped there) or
  `SEGV_ACCERR` (the mapping does not allow it) and `si_addr` the
  address; SIGILL `ILL_ILLOPC` and SIGFPE `FPE_INTDIV` (division by
  zero, trivm only) with `si_addr` the instruction's.

A signal does not queue: while it is pending, another one of the same
number is dropped, and the first one's siginfo stays.

### Faults

A fault (a bad address, an illegal instruction, a division by zero)
goes to the thread's handler for its signal when there is one and the
thread does not block the signal. When the handler returns, the
instruction runs again and faults again, unless the handler changed
what it depends on; a handler that cannot fix it leaves by
siglongjmp. A fault whose signal is blocked, ignored or default ends
the process, with a core file when core dumps are on.

### Calls that wait

A call that has to wait sleeps before doing anything, and is run
again from the start when it is woken (intro(2)). When a signal's
handler runs while it waits, SA_RESTART decides: the call is made
again after the handler, or it fails with EINTR, having done nothing.
poll, pause and sigsuspend fail with EINTR either way, and so do sleep,
usleep and nanosleep (msleep(2) returns the time left); fork, execve
and futex are always made again; an open of a named pipe fails with
EINTR either way (mkfifo(3)). An F_SETLKW that fails so is not waiting
any more (fcntl(2)).

### sigsetjmp and siglongjmp

**sigsetjmp** is setjmp that, when *savemask* is not 0, also keeps the
thread's signal mask; **siglongjmp** jumps back as longjmp does and
puts that mask back first. A handler left by siglongjmp to a
sigsetjmp(env, 1) has its signal unblocked again; with
sigsetjmp(env, 0), or with longjmp, the mask stays as the handler had
it. setjmp and longjmp leave the mask alone.

### How a handler runs

The kernel's call is `_sigaction2(sig, act, old)` (97); *act* and
*old* point at four words: the handler, the mask, the flags and the
trampoline, the address the handler returns to (libc passes
`__sigtramp`). The older call 35, `_sigaction(sig, handler, tramp)`,
stays for programs linked before 97: it sets the handler with
SA_RESTART and SA_NODEFER and an empty mask, which is how every
handler behaved then, and returns the old handler.

A pending signal is acted on when the thread is about to return to
user mode, one at each return, lowest number first; a blocked one
waits until it is unblocked (sigprocmask(2)). For a handler, the
kernel puts on the thread's user stack its registers, the signal mask
to put back, the call to make again after the handler (its number, or
0: SA_RESTART kept it from failing with EINTR) and the siginfo, and
enters the handler with the signal,
the siginfo's address and a null context as arguments (on trivm in
three words at the new sp and in r1..r3, on riscv64 in a0..a2) and the
trampoline as its return address. When the handler returns,
`__sigtramp` makes the sigreturn call (36), which puts back the
registers, the mask and the call to make again, and so goes on where
the signal came; another signal that comes while the handler runs
treats the handler's registers as its own, not as the waiting call's.
A change
the handler made to the mask (sigprocmask(2)) ends with it.

## EXIT STATUS

sigaction returns 0, signal the previous handler; on failure -1 (or
SIG_ERR) and `errno`. sigreturn and siglongjmp do not return to their
caller.

### Errors

- **EINVAL**: *sig* is not between 1 and 31, or *act* is given for
  SIGKILL or SIGSTOP.
- **EFAULT**: *act* or *old* is outside the process.

If sigreturn finds the saved registers unreadable (the stack was
overwritten), the process is killed with SIGSEGV; so is a process
whose stack has no room for a handler's frame.

## STANDARDS

POSIX.1, with these differences: the context a SA_SIGINFO handler gets
is null (there is no ucontext_t); there is no SA_ONSTACK and no
sigaltstack, no SA_NOCLDWAIT, no real-time signals and no sigqueue;
SIGBUS is never raised by the kernel (a misaligned access is SIGSEGV).
signal() is BSD's (SA_RESTART), as on glibc.

## SEE ALSO

kill(2), sigprocmask(2), sigsuspend(2), waitpid(2), alarm(2), pause(2), msleep(2), execve(2), fork(2), getrlimit(2), intro(2), kill(1), tdb(1)
