# READLINK(2)

## NAME

readlink - read a symbolic link

## SYNOPSIS

    #include <unistd.h>

    long readlink(char *path, char *buf, long n);

## DESCRIPTION

**readlink** copies the content of the symbolic link *path* into *buf*:
at most *n* chars, and at most 256. No null is added. The link itself
is read; earlier components of the path are followed as usual.

## EXIT STATUS

The number of chars copied; -1 and `errno` on failure. A result equal
to *n* may mean the content was cut short.

### Errors

- **ENOENT**: *path* does not exist, or cannot be looked up.
- **EINVAL**: *path* is not a symbolic link.
- **ENAMETOOLONG**: *path* is longer than 1023.
- **EFAULT**: *path* or *buf* is outside the process.

## STANDARDS

POSIX.1, except that a lookup that fails for another reason (no
permission, a component that is not a directory) also reports ENOENT.
readlinkat is in openat(2).

## SEE ALSO

symlink(2), stat(2), openat(2)
