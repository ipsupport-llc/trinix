# CHDIR(2)

## NAME

chdir - change the working directory

## SYNOPSIS

    #include <unistd.h>

    int chdir(char *path);

## DESCRIPTION

**chdir** makes *path* the working directory of the calling process,
where relative paths start. All threads of the process share it, and
fork(2) and execve(2) keep it.

The kernel also keeps the directory's path, made absolute and with
`.` and `..` taken out by name; getcwd(2) returns it. Because `..` is
removed by name, a path through a symbolic link to a directory is kept
as written, not as the link's target.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **ENOENT**: *path* does not exist or is empty.
- **ENOTDIR**: *path* or a component of it is not a directory.
- **EACCES**: no search (x) permission on *path* or on a directory
  on the way.
- **ENAMETOOLONG**: the path, or the resulting absolute path, is
  longer than 1023.
- **EFAULT**: *path* is outside the process.

## STANDARDS

POSIX.1. fchdir is not supported (libc's fails with ENOSYS). A path
is resolved from the process's root, which chroot(2) may change.

## SEE ALSO

getcwd(2), chroot(2), open(2), sh(1)
