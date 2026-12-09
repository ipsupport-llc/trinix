# READ(2)

## NAME

read - read from a descriptor

## SYNOPSIS

    #include <unistd.h>

    long read(int fd, void *buf, size_t n);

## DESCRIPTION

**read** reads up to *n* units into *buf* from the file open on *fd*,
starting at its offset, and moves the offset on by what it read. On
trivm a unit is a tryte, so a text file gives one character (a Unicode
code point) per char; on riscv64 a unit is a byte.

What a read gives depends on what is open:

- **A regular file**: up to *n* units, fewer at the end of the file, 0
  at or past the end.
- **A directory**: its raw entries, each a word (the inode number, 0
  for a free slot) followed by 24 chars of name. libc's readdir uses
  this.
- **A pipe**: what is in it, up to *n*. An empty pipe waits for a
  writer; once every write end is closed it gives 0.
- **A terminal** (the console, a pty slave, /dev/tty): in canonical
  mode one line at most, else what VMIN and VTIME allow. A pty slave
  whose master has closed reads 0.
- **A socket**: what has arrived. Streams and AF_UNIX datagrams
  return up to one page (2187 trytes on trivm, 4096 bytes on riscv64).
  IPv4 datagrams can be larger. See socket(2).
- **/proc** files are made up as they are read.
- **/dev/null** gives 0, **/dev/zero** zeros, **/dev/random** random
  units, **/dev/disk** the disk's raw blocks.

With `O_NONBLOCK` set (open(2), fcntl(2), or FIONBIO in ioctl(2)) a
pipe, terminal, pty or socket that has nothing to give fails with
EAGAIN instead of waiting. A read that waits and is interrupted by a
signal runs again after the handler.

## EXIT STATUS

The number of units read, 0 at the end of the file; -1 and `errno` on
failure.

### Errors

- **EBADF**: *fd* is not open, or not open for reading.
- **EINVAL**: *n* is negative.
- **EFAULT**: *buf* is outside the process (when nothing was read yet).
- **EAGAIN**: non-blocking and nothing to read, or a socket's receive
  timeout passed.
- **ENXIO**: a device without a driver.

## STANDARDS

POSIX.1. *n* is a count of trytes on trivm. Reading a directory is
allowed and gives the file system's raw entries. A read that waits
and is ended by a signal handler without SA_RESTART fails with EINTR,
having read nothing (intro(2)); one that has read something returns
that.

## SEE ALSO

write(2), open(2), lseek(2), pipe(2), poll(2), fcntl(2), socket(2), tty(4), null(4), zero(4), random(4), disk(4)
