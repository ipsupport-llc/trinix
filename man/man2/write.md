# WRITE(2)

## NAME

write - write to a descriptor

## SYNOPSIS

    #include <unistd.h>

    long write(int fd, void *buf, size_t n);

## DESCRIPTION

**write** writes *n* units from *buf* to the file open on *fd* at its
offset, and moves the offset on. With `O_APPEND` each write goes to
the end of the file first. A write past the end makes the file longer;
a gap reads as zeros.

- **A regular file** grows up to the file system's largest file; a
  full disk stops the write short (ENOSPC if nothing was written).
- **A pipe** takes what fits in its buffer (2187 units). A full pipe
  waits for a reader. With no reader left, the writer gets SIGPIPE and
  EPIPE.
- **A terminal** writes everything, after OPOST/ONLCR processing (on
  the console the machine adds the carriage return, console(4)). A pty slave whose master has closed gives EIO.
- **A socket** sends; see socket(2). A stream socket whose peer has
  gone gives SIGPIPE and EPIPE.
- **/dev/null**, **/dev/zero** and **/dev/random** take anything;
  **/dev/disk** writes raw blocks, for root only.

The kernel call (4) may write less than *n*, as a pipe does when it has
less room. libc's **write** calls it again for the rest until all *n*
are written or an error comes; it then returns what was written, or -1
if nothing was.

With `O_NONBLOCK` a write that would wait fails with EAGAIN (libc
returns the part written before that). A write that waits and is
interrupted by a signal runs again after the handler.

## EXIT STATUS

The number of units written; -1 and `errno` on failure.

### Errors

- **EBADF**: *fd* is not open, or not open for writing.
- **EINVAL**: *n* is negative.
- **EFAULT**: *buf* is outside the process.
- **EAGAIN**: non-blocking and no room, or a socket's send timeout
  passed.
- **EPIPE**: a pipe without readers or a closed socket; SIGPIPE comes
  with it.
- **ENOSPC**: the disk is full.
- **EFBIG**: past the largest file TFS can hold.
- **EROFS**: the root file system is read-only.
- **EACCES**: /dev/disk, written by someone other than root.
- **EIO**: a pty slave without its master.
- **EISDIR**: the file is a directory.

## STANDARDS

POSIX.1. *n* counts trytes on trivm. Writes to a pipe are not atomic:
a write of up to `PIPE_BUF` (2187) is cut short when the pipe has
less room, and the rest goes in a later call. libc's write loops until
everything is written, which POSIX does not require.

## SEE ALSO

read(2), open(2), lseek(2), pipe(2), poll(2), fcntl(2), socket(2), sigaction(2), tty(4), pty(4), disk(4)
