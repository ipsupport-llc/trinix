# GETCWD(2)

## NAME

getcwd - the path of the working directory

## SYNOPSIS

    #include <unistd.h>

    char *getcwd(char *buf, long n);

## DESCRIPTION

**getcwd** copies the absolute path of the working directory, with its
terminating null, into *buf*, which holds *n* chars. The path is the
one the kernel recorded at chdir(2), so it is never longer than 1023
and it does not see a directory renamed or removed since.

The kernel call (22) returns the length of the path; libc's getcwd
returns *buf*.

## EXIT STATUS

*buf*; a null pointer and `errno` on failure.

### Errors

- **EINVAL**: *n* is too small for the path and its null.
- **EFAULT**: *buf* is outside the process.

## STANDARDS

POSIX.1, except that a short buffer gives EINVAL, not ERANGE, and a
null *buf* is not allocated for the caller.

## SEE ALSO

chdir(2), sh(1)
