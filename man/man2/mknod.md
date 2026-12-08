# MKNOD(2)

## NAME

mknod, mkfifo - make a named pipe or a device file

## SYNOPSIS

    #include <sys/stat.h>
    #include <sys/sysmacros.h>

    int mknod(char *path, long mode, long dev);
    int mkfifo(char *path, long mode);

    makedev(major, minor)      major * 256 + minor

## DESCRIPTION

**mknod** makes the file *path* of the type in *mode*'s `S_IFMT` bits,
with *mode*'s permission bits less the umask:

- `S_IFIFO`: a named pipe (FIFO). Anyone may make one; *dev* is not
  used.
- `S_IFCHR`: a device file, for root only. *dev* is
  `makedev(major, minor)`; the minor must be below 81, the disk's
  limit (an inode keeps `major * 81 + minor`). The majors are those of
  /dev: console(4) 1, null(4) 2, zero(4) 3, random(4) 4, disk(4) 5, the
  pty(4) masters 6 and slaves 7, tty(4) 8.

**mkfifo** is `mknod(path, S_IFIFO | mode, 0)`.

A named pipe is a pipe(2) reached by name: every open of the file for
reading gives a read end and every open for writing a write end of
one pipe, which lives while any of them is open; its data never
reaches the disk. stat(2) and fstat show `S_IFIFO`, lseek(2) fails
with ESPIPE, and ls(1) shows `p`.

How opening and waiting go (open(2)):

- `O_RDONLY` waits until a writer has the pipe open, `O_WRONLY` until
  a reader has. An opener that waits already counts as a reader or a
  writer, so two that wait for each other both open, and a writer that
  opened and closed while a reader waited still ends the reader's wait
  (its first read then gives end of file).
- `O_RDONLY | O_NONBLOCK` opens at once; a read with no data and no
  writer gives 0, with a writer EAGAIN.
- `O_WRONLY | O_NONBLOCK` with no reader fails with ENXIO.
- `O_RDWR` makes the file both ends and never waits (as on Linux).
- A signal with a handler ends the wait: open fails with EINTR, and
  the opener no longer counts. A stopped opener goes on waiting when it
  continues.
- After the open, reads and writes are a pipe's: a read with no data
  waits, or gives end of file (0) once every writer has closed it; a
  write with no reader left fails with EPIPE and SIGPIPE.
- When the last end of the pipe is closed, data still in it is lost.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EEXIST**: *path* exists.
- **EINVAL**: the type is not `S_IFIFO` or `S_IFCHR` (trinix has no
  block devices; regular files are made with open(2), directories
  with mkdir(2), sockets by bind), or a device's minor is 81 or more.
- **EPERM**: `S_IFCHR` and the effective uid is not 0.
- **EACCES**: no write or search permission on the directory.
- **ENOENT**, **ENOTDIR**: a directory of *path* is missing or is not
  one.
- **ENOSPC**: no free inode or room in the directory.
- **EROFS**: the root file system is read-only.
- **EFAULT**: *path* is outside the process.

open(2) of a named pipe fails with **ENXIO** for `O_WRONLY |
O_NONBLOCK` with no reader.

## STANDARDS

POSIX.1. Opening a FIFO with `O_RDWR` is undefined in POSIX; trinix
does what Linux does. There is no SA_RESTART: a handler always makes a
waiting open fail with EINTR. mknod of a regular file (Linux makes one)
is EINVAL.

## SEE ALSO

mkfifo(1), mknod(8), pipe(2), open(2), stat(2)
