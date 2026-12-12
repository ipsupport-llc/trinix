# FCNTL(2)

## NAME

fcntl - descriptor flags, file status flags and record locks

## SYNOPSIS

    #include <fcntl.h>

    int fcntl(int fd, int cmd, ...);

    struct flock {
        short l_type;       /* F_RDLCK, F_WRLCK, F_UNLCK */
        short l_whence;     /* SEEK_SET, SEEK_CUR, SEEK_END */
        long l_start;
        long l_len;         /* 0: to the end of the file and beyond */
        long l_pid;         /* F_GETLK: the holder */
    };

## DESCRIPTION

**fcntl** does *cmd* on the descriptor *fd*:

- `F_DUPFD` (0): a new descriptor for the same file, the lowest free
  one at or above the third argument.
- `F_GETFD` (1), `F_SETFD` (2): read or set the descriptor's flags; the
  only one is `FD_CLOEXEC` (1), close on execve(2).
- `F_GETFL` (3): the access mode (`O_RDONLY`, `O_WRONLY`, `O_RDWR`)
  plus `O_NONBLOCK` and `O_APPEND` when they are set.
- `F_SETFL` (4): set `O_NONBLOCK` and `O_APPEND` from the third
  argument; other bits are ignored. The flags belong to the open file,
  so every descriptor shared with it through dup(2) or fork(2) sees
  the change.
- `F_GETLK` (5), `F_SETLK` (6), `F_SETLKW` (7): record locks, with a
  pointer to `struct flock` as the third argument.
- `F_CLOSEM` (10) closes every open descriptor numbered *fd* or higher
  and returns 0. The lower bound can be an unused descriptor number.

### Record locks

A lock belongs to a process and a file (whatever descriptor set it)
and covers the units from `l_start`, counted from `l_whence` (the
start, the descriptor's offset, or the file's size), for `l_len`
units; an `l_len` of 0 runs to the end and beyond, a negative one ends
at `l_start`. The units are trytes on trivm and bytes on riscv64.

A shared lock (`F_RDLCK`, the descriptor must be readable) may overlap
other processes' shared locks; an exclusive one (`F_WRLCK`, writable)
conflicts with any other process's lock on the same units. A process
has one lock on a unit: a new lock or `F_UNLCK` replaces what it
covers of the process's own, so ranges split and touching ranges of a
type merge.

`F_SETLK` fails with EAGAIN on a conflict. `F_SETLKW` waits until the
conflicting lock is gone; a signal handler ends the wait with EINTR,
or the call runs again after it when it has SA_RESTART
(sigaction(2)). It fails with EDEADLK when the holder
is itself waiting for a lock this process holds. `F_GETLK` reports
the first lock that would conflict, with `l_whence` SEEK_SET and its
holder in `l_pid`, or sets `l_type` to `F_UNLCK` when there is none.

Closing any descriptor of the file releases all of the process's locks
on it, and so do exit and the close-on-exec closes of execve. A child
does not inherit locks. The locks are advisory: read and write ignore
them. The system holds up to `kernel.maxlocks` of them (sysctl,
default 4096).

## EXIT STATUS

F_DUPFD: the new descriptor. F_GETFD: the flags. F_GETFL: the access
mode and flags. The others: 0. On failure -1 and `errno`.

### Errors

- **EBADF**: a negative lower bound for `F_CLOSEM` or a closed
  descriptor for the other commands. A shared lock needs a readable
  descriptor and an exclusive lock needs a writable one.
- **EINVAL**: an unknown *cmd*; F_DUPFD from a negative descriptor or
  one at or above the soft RLIMIT_NOFILE; a lock on something that is
  not a regular file, with a bad `l_type` or `l_whence`, starting
  before 0, or F_GETLK with F_UNLCK.
- **EMFILE**: F_DUPFD found no free descriptor below the limit.
- **EAGAIN**: F_SETLK met a conflicting lock.
- **EDEADLK**: F_SETLKW would wait in a cycle.
- **EINTR**: a signal handler without SA_RESTART ended F_SETLKW's wait.
- **ENOLCK**: the system's locks are at `kernel.maxlocks`.
- **EFAULT**: the `struct flock` is outside the process.

## STANDARDS

POSIX.1 with Linux's numbers and the BSD extension `F_CLOSEM`. flock(2)'s locks are apart from these:
neither kind meets the other. Not done: mandatory locks, open file
description locks (`F_OFD_*`), `F_DUPFD_CLOEXEC`,
`F_GETOWN`/`F_SETOWN` and a timeout for F_SETLKW.

## SEE ALSO

closefrom(3), open(2), dup(2), close(2), execve(2), ioctl(2), getrlimit(2), flock(2), sysctl(8)
