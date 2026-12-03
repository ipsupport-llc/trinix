# CHOWN(2)

## NAME

chown, lchown - change a file's owner and group

## SYNOPSIS

    #include <unistd.h>

    int chown(char *path, int uid, int gid);
    int lchown(char *path, int uid, int gid);

## DESCRIPTION

**chown** sets the owner of the file *path* to *uid* and its group to
*gid*; a value of -1 leaves that one as it is. Symbolic links are
followed. Only root may call it. A change clears the setuid and
setgid bits.

**lchown** is the same call in libc: it follows a symbolic link too.
fchown is not supported (it fails with ENOSYS).

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EPERM**: the caller's effective uid is not 0.
- **ENOENT**, **ENOTDIR**, **EACCES**, **ENAMETOOLONG**: the path
  cannot be looked up.
- **EROFS**: the root file system is read-only.
- **EFAULT**: *path* is outside the process.

## STANDARDS

POSIX.1 restricted as `_POSIX_CHOWN_RESTRICTED` allows: only root
changes owners, and an owner cannot even give the file to one of its
own groups. lchown does not act on the link itself; fchown is missing.
fchownat is in openat(2).

## SEE ALSO

chmod(2), stat(2), getuid(2), openat(2), passwd(5), group(5)
