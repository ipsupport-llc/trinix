# OPEN(2)

## NAME

open, creat - open a file

## SYNOPSIS

    #include <fcntl.h>

    int open(char *path, int flags, ...);      /* a mode with O_CREAT */
    int creat(char *path, int mode);

## DESCRIPTION

**open** opens the file *path* and returns a new descriptor for it,
the lowest one free. *flags* holds one of

- `O_RDONLY` (0): for reading,
- `O_WRONLY` (1): for writing,
- `O_RDWR` (2): both,

plus any of

- `O_CREAT` (64): make the file if it does not exist, with the mode
  given as the third argument, less the umask; a mode of 0 means 0666.
  The new file belongs to the effective uid and gid. An existing file
  is opened as it is.
- `O_TRUNC` (512): cut a regular file opened for writing to length 0.
- `O_APPEND` (1024): every write goes to the end of the file.
- `O_NONBLOCK` (2048): reads and writes that would wait fail with
  EAGAIN instead.
- `O_CLOEXEC` (524288): close the descriptor on execve(2).
- `O_NOCTTY` (256): opening a pty slave does not make it the
  controlling terminal.

A symbolic link is followed, the last component included.

Permissions are checked against the effective uid and the effective
gid: reading needs r, writing needs w, on the file; every directory on
the way needs x. A file made by this call is not checked. A directory
may be opened for reading only (its raw entries, see read(2)).

Opening a device runs its driver: /dev/tty is the caller's
controlling terminal, a pty master gives EBUSY while it is in use, and
a session leader without a terminal that opens a pty slave without
`O_NOCTTY` takes it as its controlling terminal.

Opening a named pipe gives an end of its pipe. `O_RDONLY` waits until
a writer has it open and `O_WRONLY` until a reader has; `O_RDWR` never
waits. With `O_NONBLOCK` a reader opens at once and a writer without a
reader fails with ENXIO (mknod(2)). A signal handler ends the wait with
EINTR.

**creat** is `open(path, O_WRONLY | O_CREAT | O_TRUNC, mode)`.

## EXIT STATUS

The new descriptor; -1 and `errno` on failure.

### Errors

- **ENOENT**: a component of the path does not exist, *path* is empty,
  or symbolic links nest more than 8 deep.
- **ENOTDIR**: a component of the path is not a directory.
- **ENAMETOOLONG**: the path is longer than 1023, or a name than 255.
- **EACCES**: permission denied, on the file or on a directory.
- **EISDIR**: a directory opened for writing.
- **EEXIST**: O_CREAT on a name that exists but cannot be opened as a
  file, such as a symbolic link to nothing; with O_CREAT and
  `O_EXCL`, on any name that exists, a symbolic link included.
- **ELOOP**: `O_NOFOLLOW` and the last component is a symbolic link.
- **EROFS**: writing or truncating, or creating, on the read-only root.
- **ENXIO**: the file is a socket, /dev/tty with no controlling
  terminal, a pty number out of range, or a named pipe opened
  `O_WRONLY | O_NONBLOCK` with no reader.
- **EINTR**: a signal handler ran while the open of a named pipe
  waited.
- **EIO**: /dev/tty when the pty behind it is gone.
- **EBUSY**: a pty master already open.
- **EMFILE**: no descriptor below the soft RLIMIT_NOFILE.
- **ENFILE**: the system's open files are at `kernel.maxfiles`.
- **ENOSPC**: no free inode or no room in the directory.
- **EFAULT**: *path* is outside the process.

## STANDARDS

POSIX.1 with Linux's flag values. `O_EXCL` with O_CREAT makes the file
or fails, in the same lookup, and never follows a link at the last
component; `O_NOFOLLOW` refuses a link there. Not done: `O_DIRECTORY`,
which is defined but ignored; `O_SYNC` and the like
(the disk cache writes through; fsync(2) puts the disk on the host's).
A named pipe opened `O_RDWR` does not wait, as on Linux (POSIX leaves
it undefined). Group permission is checked with the
effective gid alone: there are no supplementary groups. A mode of 0
with O_CREAT gives 0666 less the umask, not 0.

## SEE ALSO

close(2), read(2), write(2), openat(2), umask(2), fcntl(2), stat(2), access(2), mknod(2), fsync(2), pty(4), tty(4)
