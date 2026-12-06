# DUP(2)

## NAME

dup, dup2 - copy a descriptor

## SYNOPSIS

    #include <unistd.h>

    int dup(int fd);
    int dup2(int old, int new_);

## DESCRIPTION

**dup** returns a new descriptor, the lowest free one, for the same
open file as *fd*. The two share the file's offset and its flags
(O_APPEND, O_NONBLOCK); the new one is not close-on-exec.

**dup2** makes *new_* a copy of *old*. If *new_* was open, its file is
closed first (and the process's record locks on that file go). If
*old* and *new_* are the same, dup2 does nothing and returns *new_*.
The close-on-exec flag of *new_* is cleared.

`fcntl(fd, F_DUPFD, from)` is the third way: the lowest free
descriptor at or above *from*.

## EXIT STATUS

The new descriptor; -1 and `errno` on failure.

### Errors

- **EBADF**: *fd* or *old* is not open, or *new_* is negative or at
  or above the soft RLIMIT_NOFILE.
- **EMFILE**: (dup) no free descriptor below the soft RLIMIT_NOFILE.
- **ENOMEM**: the descriptor table could not grow.

## STANDARDS

POSIX.1.

## SEE ALSO

open(2), close(2), fcntl(2), pipe(2), getrlimit(2), sh(1)
