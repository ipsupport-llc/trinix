# CHOWN(2)

## NAME

chown, fchown, lchown - change a file's owner and group

## SYNOPSIS

    #include <unistd.h>

    int chown(char *path, int uid, int gid);
    int fchown(int fd, int uid, int gid);
    int lchown(char *path, int uid, int gid);

## DESCRIPTION

**chown** sets the owner of the file *path* to *uid* and its group to
*gid*; a value of -1 leaves that one as it is. Symbolic links are
followed. Root may set any owner and group. The file's owner may keep
the owner as it is (its own uid, or -1) and set the group to its own
group (the caller's effective gid) or leave it, so `chown -R me ~` in
one's own home works; giving a file to another user needs root. A
change clears the setuid and setgid bits.

**fchown** does the same to the file open on *fd*, with the same
rules.

**lchown** is the same call in libc: it follows a symbolic link too.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EPERM**: the caller is not root and not the file's owner, or it
  asked for another owner or a group not its own.
- **ENOENT**, **ENOTDIR**, **EACCES**, **ENAMETOOLONG**: the path
  cannot be looked up.
- **EROFS**: the root file system is read-only.
- **EFAULT**: *path* is outside the process.
- **EBADF**: *fd* is not open on a file (fchown).

## STANDARDS

POSIX.1 with `_POSIX_CHOWN_RESTRICTED`: only root changes owners; the
owner may set the group to its effective group (trinix keeps no
supplementary groups in the kernel). lchown does not act on the link itself.
fchownat is in openat(2).

## SEE ALSO

chmod(2), stat(2), getuid(2), openat(2), passwd(5), group(5)
