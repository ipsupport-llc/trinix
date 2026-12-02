# POLL(2)

## NAME

poll, select - wait until descriptors are ready

## SYNOPSIS

    #include <poll.h>

    struct pollfd { long fd; long events, revents; };
    int poll(struct pollfd *fds, nfds_t n, int timeout);

    #include <sys/select.h>

    int select(int n, fd_set *r, fd_set *w, fd_set *e, struct timeval *tv);

## DESCRIPTION

**poll** looks at the *n* descriptors in *fds*. For each it sets
`revents` to what is true now of what `events` asked for, `POLLIN`
(there is something to read) and `POLLOUT` (a write would not wait),
plus these whether asked for or not:

- `POLLHUP`: the other end is gone (a pipe without writers, a hung-up
  pty, a closed connection);
- `POLLERR`: a pipe without readers, a socket error;
- `POLLNVAL`: *fd* is not open.

A negative `fd` is skipped and its `revents` is 0. A regular file or
a device without a driver of its own is always ready for both.

If something is ready, or *timeout* is 0, poll returns at once.
Otherwise it waits until something may have changed, then looks
again, until something is ready or *timeout* milliseconds have passed;
a negative *timeout* waits for ever. After a signal handler, poll
runs again with its whole *timeout* from the start.

**select** is libc over poll: the descriptors below *n* set in *r*,
*w* or *e* are polled for reading and writing, the sets are rewritten
with those that are ready, and `*tv` (when given) is set to 0. A hangup
or an error counts as readable; the error set is never filled. A
descriptor that is not open makes select fail with EBADF.

## EXIT STATUS

The number of descriptors with a non-zero `revents` (for select, the
bits set), 0 when the time ran out; -1 and `errno` on failure.

### Errors

- **EINVAL**: *n* is negative or above the soft RLIMIT_NOFILE (for
  select, above FD_SETSIZE, 1024).
- **EFAULT**: *fds* is outside the process.
- **EBADF**: (select) a descriptor in a set is not open.

## STANDARDS

POSIX.1, with these differences: a call interrupted by a signal is not
ended with EINTR but made again, with its full timeout; `struct
pollfd` is three longs; `POLLPRI` and the RD/WR band flags are never
reported. pselect and ppoll are not provided.

## SEE ALSO

read(2), write(2), pipe(2), socket(2), fcntl(2), getrlimit(2), msleep(2), tty(4), pty(4)
