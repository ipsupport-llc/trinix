# WAITPID(2)

## NAME

waitpid - wait for a child to end, stop or continue

## SYNOPSIS

    #include <sys/wait.h>

    int waitpid(int pid, int *status, int options);

    WNOHANG 1  WUNTRACED 2  WCONTINUED 8
    WIFEXITED(s)  WEXITSTATUS(s)  WIFSIGNALED(s)  WTERMSIG(s)  WCOREDUMP(s)
    WIFSTOPPED(s)  WSTOPSIG(s)  WIFCONTINUED(s)

    int _waitpid(int pid, int *status, int options);   /* the call, 85 */

## DESCRIPTION

**waitpid** waits for a change in a child of the calling process and
returns the child's pid. Which children it looks at depends on *pid*:

- *pid* > 0: the child *pid*;
- *pid* = -1: any child;
- *pid* = 0: any child in the caller's process group;
- *pid* < -1: any child in the process group -*pid*.

A child that has ended is always reported; waitpid then frees its
process slot. With *options*:

- **WUNTRACED**: also report a child that has stopped (job control:
  SIGSTOP, SIGTSTP, SIGTTIN, SIGTTOU; kill(2));
- **WCONTINUED**: also report a stopped child that has continued
  (SIGCONT);
- **WNOHANG**: return 0 at once when no such child has changed,
  instead of waiting.

A stop is reported once, and only while the child is still stopped: a
child that was continued before the parent waited reports the
continue (with WCONTINUED), not the stop. A continue is reported once,
until the child stops again. Any thread of the process may wait; the
children belong to the process.

If *status* is not null, the child's status is stored there in the
POSIX encoding, which the macros of `<sys/wait.h>` take apart:

| status | what | macros |
|---|---|---|
| code × 256 | it exited with code (0 to 255) | WIFEXITED, WEXITSTATUS |
| signal | a signal killed it | WIFSIGNALED, WTERMSIG |
| signal + 128 | the same, and it left a core file | WCOREDUMP |
| signal × 256 + 127 | it stopped on that signal | WIFSTOPPED, WSTOPSIG |
| 65535 (0xffff) | it continued | WIFCONTINUED |

The parent of a child that stops or continues also gets SIGCHLD.

The kernel's call 85 takes the arguments as libc does and writes the
POSIX status itself. On a kernel without call 85 (ENOSYS: an older
system running a newer program) libc falls back to the older calls
7 and 55, which wait for any child (wait(2)): a given pid's status is
found by collecting the others' into a store of 16 for later calls,
stops are never reported, and *pid* 0 or below means any child.

## EXIT STATUS

The pid of the child; 0 with WNOHANG when no child has changed; -1 and
`errno` on failure.

### Errors

- **ECHILD**: the process has no child that *pid* selects.
- **EFAULT**: *status* points outside the process.

## EXAMPLES

    int st, pid = waitpid(-1, &st, WUNTRACED);
    if (WIFSTOPPED(st)) printf("%d stopped by %d\n", pid, WSTOPSIG(st));
    else if (WIFEXITED(st)) printf("%d exited %d\n", pid, WEXITSTATUS(st));

## STANDARDS

POSIX.1, with these differences: a wait is not interrupted by a
signal (it runs again after the handler, so there is no EINTR), and
an unknown bit in *options* is not refused. SA_NOCLDSTOP is not
honored: SIGCHLD comes on a stop and a continue too. There is no
waitid, wait3 or wait4, and no WNOWAIT.

## SEE ALSO

wait(2), fork(2), _exit(2), kill(2), sigaction(2), setpgid(2), sh(1)
