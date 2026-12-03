# CHMOD(2)

## NAME

chmod, fchmod - change a file's permission bits

## SYNOPSIS

    #include <sys/stat.h>

    int chmod(char *path, long mode);
    int fchmod(int fd, long mode);

## DESCRIPTION

**chmod** sets the permission bits of the file *path* (following
symbolic links) to *mode*; **fchmod** does it for the file open on
*fd*. The bits are the low twelve of *mode*:

- 0400, 0200, 0100: read, write, execute (search) for the owner;
- 040, 020, 010: the same for the group; 04, 02, 01: for others;
- 04000 setuid and 02000 setgid: execve(2) takes the file's owner or
  group as the effective id;
- 01000 sticky: kept, but it has no effect.

Only the file's owner (by effective uid) or root may change them.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EPERM**: the caller is neither the owner nor root.
- **ENOENT**, **ENOTDIR**, **EACCES**, **ENAMETOOLONG**: (chmod) the
  path cannot be looked up.
- **EBADF**: (fchmod) *fd* is not open, or is a pipe or socket.
- **EROFS**: the root file system is read-only.
- **EFAULT**: *path* is outside the process.

## STANDARDS

POSIX.1. An owner who is not in the file's group may still set its
setgid bit; the change time is not recorded (a file has one time).
fchmodat is in openat(2).

## SEE ALSO

chown(2), stat(2), umask(2), access(2), open(2), openat(2)
