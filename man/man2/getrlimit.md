# GETRLIMIT(2)

## NAME

getrlimit, setrlimit - resource limits

## SYNOPSIS

    #include <sys/resource.h>

    struct rlimit { long rlim_cur, rlim_max; };
    int getrlimit(int res, struct rlimit *r);
    int setrlimit(int res, const struct rlimit *r);

    int _rlimit(long res, const struct rlimit *nw, struct rlimit *old);  /* the call, 76 */
    int _corelimit(long on);                                             /* the call, 70 */

## DESCRIPTION

Each resource has a soft limit, `rlim_cur`, which is what is enforced,
and a hard limit, `rlim_max`, the most the soft one may be raised to.
The kernel keeps two resources; the others read as `RLIM_INFINITY` and
setting them does nothing.

- **RLIMIT_NOFILE** (7): how many descriptors the process may have.
  The initial soft limit is 256. The hard limit starts at 4096 on
  trivm and 65536 on riscv64 and x86-64. The soft limit is checked where a
  descriptor is handed out: open, dup, pipe, socket and accept fail
  with EMFILE beyond it, dup2 to a descriptor at or above it with
  EBADF, F_DUPFD from one with EINVAL; poll takes at most that many
  descriptors. Descriptors already open above a lowered soft limit
  stay usable. Anyone may lower the hard limit; only root may raise
  it, and never above the sysctl `fs.nr_open` (65536 by default).
  `sysconf(_SC_OPEN_MAX)` and `getdtablesize()` give the soft limit.
- **RLIMIT_CORE** (4): on or off. A soft limit of 0 turns the process's
  core dumps off, anything else turns them on; the hard limit reads as
  unlimited and cannot be changed.

The limits are per process, shared by its threads, inherited by
fork(2) and kept by execve(2).

The kernel's call is `rlimit(res, new, old)` (76): *new* and *old*
point to `{cur, max}` or are null; it sets from *new*, then reports
the previous values in *old*. The older call `corelimit(on)` (70) is
RLIMIT_CORE alone: 1 on, 0 off, -1 only asks; it returns 1 or 0, the
setting before the call. libc declares no public name for it.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EINVAL**: *res* is negative or not below RLIM_NLIMITS; a negative
  limit; a soft limit above the hard one.
- **EPERM**: raising the hard RLIMIT_NOFILE without being root, or
  above `fs.nr_open` (RLIM_INFINITY is above it).
- **EFAULT**: *r* is outside the process.

## STANDARDS

POSIX.1 for the two resources the kernel has. RLIMIT_CPU, FSIZE, DATA,
STACK, NPROC and AS are accepted and ignored. RLIM_INFINITY is
LONG_MAX; on riscv64 the kernel's unlimited hard core limit is the
largest trivm word, not LONG_MAX, so it does not compare equal to
RLIM_INFINITY there.

## SEE ALSO

fork(2), open(2), dup(2), fcntl(2), poll(2), sigaction(2), sh(1), sysctl(8)
