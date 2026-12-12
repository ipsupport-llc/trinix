# UTIME(2)

## NAME

utime, futimens, utimensat, utimes - set a file's time

## SYNOPSIS

    #include <utime.h>

    int utime(char *path, struct utimbuf *t);
    struct utimbuf { time_t actime, modtime; };

    #include <sys/stat.h>

    int futimens(int fd, struct timespec *t);
    int utimensat(int dirfd, char *path, struct timespec *t, int flags);

    #include <sys/time.h>

    int utimes(const char *path, const struct timeval *tv);

## DESCRIPTION

A trinix file has one time, that of its last change. These calls set
it.

**utime** sets the time of the file *path* (following symbolic links)
to `t->modtime`, or to now when *t* is null. `actime` is ignored.

**futimens** sets the time of the file open on *fd* to `t[1]`, the
modification time, in whole seconds; `t[0]` is ignored. A null *t*,
or `t[1].tv_nsec` equal to `UTIME_NOW`, means now; `UTIME_OMIT` leaves
the time alone and returns 0.

**utimensat** is the same for *path*; *dirfd* and *flags* are not
looked at, so a relative path starts at the working directory and a
symbolic link is followed. **utimes** takes `tv[1].tv_sec`.

The kernel has two calls, utime(path, mtime) (52) and futimens(fd,
mtime) (53), where an mtime below 0 means now. Only the file's owner or
root may set the time, now included.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EPERM**: the caller is neither the owner nor root.
- **ENOENT**, **ENOTDIR**, **EACCES**, **ENAMETOOLONG**: the path
  cannot be looked up.
- **EBADF**: (futimens) *fd* is not open, or is a pipe or socket.
- **EROFS**: the root file system is read-only.
- **EFAULT**: *path* is outside the process.

## STANDARDS

POSIX.1, with these differences: there is no access time and no
change time, only one modification time in seconds; setting it to now
needs ownership, where POSIX lets anyone with write permission do it;
and utimensat ignores *dirfd* and *flags*.

## SEE ALSO

stat(2), time(2), truncate(2)
