# FSYNC(2)

## NAME

fsync, fdatasync - put a file's writes on the host's disk

## SYNOPSIS

    #include <unistd.h>

    int fsync(int fd);
    int fdatasync(int fd);

## DESCRIPTION

**fsync** returns once what was written to the file *fd* is on the
disk for good. On trinix every write already reaches the disk when it
is made (the kernel's cache writes through); the disk is a file of the
host that runs the emulator, and the host may still hold the writes in
its own cache. fsync makes the emulator write the disk image to the
host's disk (fsync on the host, F_FULLFSYNC on macOS; FlushFileBuffers
on Windows) and waits for it. When nothing was written since the last
flush, there is nothing to ask of the host and it returns at once.

*fd* may be open for reading only: the call needs no more.

It flushes the whole disk, not only *fd*'s file: every write of every
file so far, the same as sync(2). **fdatasync** is fsync.

On an emulator older than the disk's flush command there is nothing to
ask for, and both return 0 at once.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EBADF**: *fd* is not an open descriptor.
- **EINVAL**: *fd* is a pipe, a named pipe, a socket, or a device
  other than /dev/disk.
- **EIO**: the host could not write the image.

## STANDARDS

POSIX.1. System call 82 (docs/OS.md "sync"); fsync on one file flushes
every file, which POSIX allows.

## SEE ALSO

sync(2), sync(1), open(2), write(2), kinstall(8)
