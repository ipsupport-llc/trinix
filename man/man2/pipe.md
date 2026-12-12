# PIPE(2)

## NAME

pipe - make a pipe

## SYNOPSIS

    #include <unistd.h>

    int pipe(int *fds);

## DESCRIPTION

**pipe** makes a one-way channel and stores two descriptors in
*fds*: `fds[0]` reads from it and `fds[1]` writes to it. What is
written comes out in order; nothing is lost or duplicated.

The pipe holds 2187 units (one page frame on trivm: trytes; on
riscv64 the same count of bytes). A read of an empty pipe waits for
data and gives 0 once every write end is closed. A write to a full
pipe waits for room; with no read end left it raises SIGPIPE and fails
with EPIPE. A write takes what fits and returns that count (libc's
write(2) then writes the rest). With `O_NONBLOCK` (fcntl(2)) a read
or write that would wait fails with EAGAIN.

poll(2) reports POLLIN when there is data, POLLOUT when there is room,
POLLHUP on the read end once the writers are gone, and POLLERR on the
write end once the readers are gone. fstat(2) gives type 4, a FIFO.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EMFILE**: fewer than two descriptors free below the soft
  RLIMIT_NOFILE.
- **ENFILE**: the system's open files are at `kernel.maxfiles`.
- **ENOMEM**: no frame for the buffer.
- **EFAULT**: *fds* is outside the process.

## STANDARDS

POSIX.1, but a write of up to `PIPE_BUF` (2187) is not atomic: it is
cut short when the pipe has less room. Named pipes are the same pipe
opened by name (mknod(2)); their open waits for the other side, and
poll on a reader that opened before any writer reports no POLLHUP
until a writer has come and gone.

## SEE ALSO

read(2), write(2), close(2), dup(2), poll(2), fcntl(2), mknod(2), socket(2), sh(1)
