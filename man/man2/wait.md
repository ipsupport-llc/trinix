# WAIT(2)

## NAME

wait - wait for a child process to end

## SYNOPSIS

    #include <sys/wait.h>

    int wait(int *status);

    WIFEXITED(s)  WEXITSTATUS(s)  WIFSIGNALED(s)  WTERMSIG(s)  WCOREDUMP(s)

    int _wait(int *status);                   /* the call, 7 */
    int _waitopt(int *status, int options);   /* the call, 55: options 1 is WNOHANG */

## DESCRIPTION

**wait** waits until a child of the calling process has ended, frees
its process slot and returns its pid. If a child has ended already, it
returns at once. Any thread of the process may wait; the children
belong to the process. A child that stops is not reported: that takes
waitpid(2) with WUNTRACED.

If *status* is not null, the child's status is stored there in the
POSIX encoding: the exit code times 256 for a normal exit, or the
signal number (plus 128 when a core was dumped) for a child killed by
a signal. The macros of `<sys/wait.h>` take it apart: WIFEXITED and
WEXITSTATUS, WIFSIGNALED and WTERMSIG, WCOREDUMP.

The kernel's calls 7 and 55 wait for any child and write the kernel's
own status, an int: the exit code as given to _exit(2), or -signal,
or -(signal + 128) after a core dump. libc converts it. Call 55 takes
a second argument, 1 for WNOHANG; waitpid(2) has the call 85 of its
own and uses 55 only on a kernel without it.

## EXIT STATUS

The pid of the child; -1 and `errno` on failure.

### Errors

- **ECHILD**: the process has no children.
- **EFAULT**: *status* points outside the process.

## STANDARDS

POSIX.1, except that a wait is not interrupted by a signal: it runs
again after the handler. There is no wait3 or wait4.

## SEE ALSO

waitpid(2), fork(2), _exit(2), kill(2), sigaction(2), sh(1)
