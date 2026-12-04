# FUTEX(2)

## NAME

futex - wait on or wake a word in memory

## SYNOPSIS

    #include <pthread.h>

    #define FUTEX_WAIT 0
    #define FUTEX_WAKE 1
    long _futex(int *addr, long op, long val, long timeout_ms);
    long __cas(long *p, long old, long nw);
    int __casi(int *p, int old, int nw);

## DESCRIPTION

**futex** lets threads sleep until another changes a word they share,
without a kernel lock for the common case where nobody waits. The
word is an int: a 27-trit word on trivm, 4 bytes on riscv64, aligned
to its size. The kernel knows it by its physical address, so threads
that see it at different addresses still meet.

- `FUTEX_WAIT` (0): if `*addr` still equals *val*, sleep until a
  FUTEX_WAKE on it, or until *timeout_ms* milliseconds have passed (0:
  no limit). The look and the sleep happen under the kernel lock, so a
  wake that follows a store to the word is never missed. On trivm the
  word is read with the CAS instruction.
- `FUTEX_WAKE` (1): wake up to *val* threads waiting on *addr*.

`__cas` and `__casi` are the machine's atomic compare-and-swap: they
store *nw* at *p* if it holds *old*, return what it held, and order
memory between harts. libc's locks are built from them and futex.

The C function returns the kernel's result as it is: a negative value
is -errno, and `errno` is not set.

## EXIT STATUS

FUTEX_WAIT: 0 when woken. FUTEX_WAKE: the number of threads woken. A
negative errno on failure.

### Errors

- **-EAGAIN**: (WAIT) `*addr` was not *val*.
- **-ETIMEDOUT**: (WAIT) the timeout passed.
- **-EINTR**: (WAIT) woken by a signal with no handler run; after a
  handler the call is made again and waits anew.
- **-EINVAL**: *addr* is null or not aligned, or *op* is neither.
- **-EFAULT**: *addr* is not mapped.

## STANDARDS

futex is as on Linux in its two basic operations; there is no
requeue, no wake-op, no priority inheritance and no private flag. The
timeout is relative, in milliseconds.

## SEE ALSO

thread_create(2), guard(2), getpid(2)
