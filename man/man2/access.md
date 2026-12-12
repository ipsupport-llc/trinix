# ACCESS(2)

## NAME

access - may the real user use this file

## SYNOPSIS

    #include <unistd.h>

    int access(char *path, int mode);

    F_OK 0   R_OK 4   W_OK 2   X_OK 1

## DESCRIPTION

**access** checks whether the process's real uid and real gid may
read (`R_OK`), write (`W_OK`) or execute (`X_OK`) the file *path*, any
combination of them, or with `F_OK` only whether it exists. A setuid
program uses it to ask what the user who ran it may do.

The check is the one open(2) and execve(2) make: the owner's bits for
the owner, the group's bits when the gid matches, else the others';
root may do anything except execute a file with no x bit at all.
Symbolic links are followed. The directories on the way are searched
with the effective ids.

## EXIT STATUS

0 when every bit asked for is allowed; -1 and `errno` otherwise.

### Errors

- **EACCES**: a permission asked for is not allowed, or a directory on
  the way cannot be searched.
- **ENOENT**: the file does not exist or *path* is empty.
- **ENOTDIR**, **ENAMETOOLONG**: the path cannot be looked up.
- **EFAULT**: *path* is outside the process.

## STANDARDS

POSIX.1, except that the path is looked up with the effective ids and
only the final file is checked with the real ones. W_OK on the
read-only root does not report EROFS. faccessat is in openat(2).

## SEE ALSO

open(2), stat(2), chmod(2), getuid(2), openat(2)
