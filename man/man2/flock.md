# FLOCK(2)

## NAME

flock - lock a whole file, shared or exclusive

## SYNOPSIS

    #include <sys/file.h>

    #define LOCK_SH 1
    #define LOCK_EX 2
    #define LOCK_NB 4
    #define LOCK_UN 8
    int flock(int fd, int op);

## DESCRIPTION

**flock** takes or drops an advisory lock on the whole file that *fd*
is open on. *op* is `LOCK_SH` (shared: other shared locks may be held
at once), `LOCK_EX` (exclusive: no other lock), either of them plus
`LOCK_NB`, or `LOCK_UN` (drop it).

The lock belongs to the open file, the thing open(2) made, not to the
descriptor or the process: dup(2) and fork(2) share it, and closing a
descriptor drops it only when that was the last descriptor of the
open file (in any process). A second open(2) of the same file, even
in the same process, is another owner and meets the lock. The mode
the file was opened in does not matter: a file open only for reading
may be locked exclusively.

When another open file holds a lock that conflicts, flock waits until
it goes; with `LOCK_NB` it fails with EWOULDBLOCK at once instead.
Taking `LOCK_SH` or `LOCK_EX` over a lock the open file already holds
changes its type; when that has to wait, the old lock is dropped
first, so the change is not atomic.

These locks and the record locks of fcntl(2) are kept apart: neither
kind meets the other. Both come from the same table, up to
`kernel.maxlocks` (sysctl(8)).

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EWOULDBLOCK** (EAGAIN): `LOCK_NB` and a conflicting lock is held.
- **EBADF**: *fd* is not an open descriptor.
- **EINVAL**: *op* is not one of the forms above, or *fd* is a pipe or
  a socket, not a file of the file system.
- **ENOLCK**: the system's locks are at `kernel.maxlocks`.

## STANDARDS

Not in POSIX; BSD's flock, as Linux has it (the locks are apart from
fcntl's and a conversion is not atomic). A wait ended by a signal
handler fails with EINTR unless the handler has SA_RESTART (intro(2)).
There is no deadlock check.

## SEE ALSO

flock(1), fcntl(2), open(2), close(2), dup(2)
