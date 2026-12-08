# TRUNCATE(2)

## NAME

truncate, ftruncate - set a file's length

## SYNOPSIS

    #include <unistd.h>

    int truncate(char *path, long len);
    int ftruncate(int fd, long len);

## DESCRIPTION

**truncate** sets the length of the regular file *path* to *len*
units (trytes on trivm, bytes on riscv64); **ftruncate** does it for
the file open on *fd*, which must be open for writing. A shorter file
loses its tail and the blocks behind it; a longer one reads as zeros
past the old end. The file's time is set to now.

truncate needs write permission on the file.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EINVAL**: *len* is negative; or (ftruncate) *fd* is not a regular
  file open for writing.
- **EFBIG**: *len* is larger than TFS's largest file.
- **EISDIR**: (truncate) *path* is not a regular file.
- **EACCES**: (truncate) no write permission.
- **ENOENT**, **ENOTDIR**, **ENAMETOOLONG**: the path cannot be looked
  up.
- **EBADF**: (ftruncate) *fd* is not open.
- **ENOSPC**: no blocks to grow the file.
- **EROFS**: the root file system is read-only.
- **EFAULT**: *path* is outside the process.

## STANDARDS

POSIX.1, except that truncate of a device or other non-regular file
gives EISDIR, and ftruncate of a descriptor not open for writing gives
EINVAL rather than EBADF.

## SEE ALSO

open(2), write(2), stat(2)
