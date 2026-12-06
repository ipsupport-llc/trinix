# UNLINK(2)

## NAME

unlink, rmdir - remove a name

## SYNOPSIS

    #include <unistd.h>

    int unlink(char *path);
    int rmdir(char *path);

## DESCRIPTION

**unlink** removes the directory entry *path* and lowers its inode's
link count. When the count reaches 0 and no process has the file open,
its blocks are freed; a file still open stays readable and writable
until it is closed.

The last component is not followed: unlinking a symbolic link removes
the link. Unlinking a socket's name leaves the socket working.

**unlink** removes an empty directory as well; **rmdir** is the same
call. A directory that holds anything besides `.` and `..` is refused.

The caller needs write and search permission on the parent directory.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **ENOENT**: *path* or a component of it does not exist, *path* is
  empty, or a directory on the way cannot be searched or is not a
  directory.
- **ENOTEMPTY**: a directory that is not empty.
- **EINVAL**: the last component is `.` or `..`.
- **EACCES**: no write permission on the parent, or the parent is in
  /proc.
- **EROFS**: the root file system is read-only.
- **ENAMETOOLONG**: the path is longer than 1023.
- **EFAULT**: *path* is outside the process.

## STANDARDS

POSIX.1, with these differences: unlink removes empty directories
(POSIX lets it refuse them), rmdir is the same call, and there is no
sticky-bit rule for shared directories. A path that cannot be looked
up gives ENOENT whatever the reason. unlinkat is in openat(2).

## SEE ALSO

link(2), rename(2), mkdir(2), symlink(2), openat(2)
