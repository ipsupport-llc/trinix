# LSEEK(2)

## NAME

lseek - move a descriptor's offset

## SYNOPSIS

    #include <unistd.h>

    long lseek(int fd, long off, int whence);

## DESCRIPTION

**lseek** sets the offset of the file open on *fd*, where the next read
or write starts:

- `SEEK_SET` (0): to *off*;
- `SEEK_CUR` (1): to the current offset plus *off*;
- `SEEK_END` (2): to the file's size plus *off*.

The offset counts trytes on trivm and bytes on riscv64. It may go past
the end of the file; a write there leaves a gap that reads as zeros.
The offset is shared by every descriptor that came from the same
open, through dup(2) or fork(2).

Regular files, directories and /dev/disk can seek. Pipes, sockets,
terminals and other devices cannot.

## EXIT STATUS

The new offset; -1 and `errno` on failure.

### Errors

- **EBADF**: *fd* is not open.
- **ESPIPE**: *fd* is a pipe, socket or a device other than the disk.
- **EINVAL**: *whence* is none of the three.

## STANDARDS

POSIX.1, except that an offset that would be negative becomes 0
instead of failing with EINVAL.

## SEE ALSO

read(2), write(2), open(2), dup(2), disk(4)
