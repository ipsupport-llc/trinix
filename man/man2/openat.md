# OPENAT(2)

## NAME

openat, fstatat, mkdirat, unlinkat, symlinkat, readlinkat, fchownat, faccessat, fchmodat, linkat, renameat - path calls relative to a directory descriptor

## SYNOPSIS

    #include <fcntl.h>

    int openat(int dirfd, char *path, int flags, ...);

    #include <sys/stat.h>

    int fstatat(int dirfd, char *path, struct stat *st, int flags);
    int mkdirat(int dirfd, char *path, long mode);
    int fchmodat(int dirfd, char *path, long mode, int flags);

    #include <unistd.h>

    int unlinkat(int dirfd, char *path, int flags);
    int symlinkat(char *target, int dirfd, char *path);
    long readlinkat(int dirfd, char *path, char *buf, long n);
    int fchownat(int dirfd, char *path, int uid, int gid, int flags);
    int faccessat(int dirfd, char *path, int mode, int flags);
    int linkat(int ofd, char *old, int nfd, char *new_, int flags);

    #include <stdio.h>

    int renameat(int ofd, char *old, int nfd, char *new_);

## DESCRIPTION

Each of these does what the call without `at` does (open(2), stat(2),
mkdir(2), chmod(2), unlink(2), symlink(2), readlink(2), chown(2),
access(2), link(2), rename(2)), but a relative *path* starts at the
directory open on *dirfd* instead of the working directory. With
*dirfd* `AT_FDCWD` (-100), or an absolute *path*, they are the plain
calls.

The kernel helps with one call, atbase(fd) (57): the calling thread's
next path lookup, whichever call makes it, starts at the directory
open on *fd*; the lookup after that is back to normal. `atbase(-100)`
clears it. libc's at-functions make this call and then the plain one.

The flags: fstatat honours `AT_SYMLINK_NOFOLLOW` (it is then lstat).
unlinkat needs no `AT_REMOVEDIR`, since unlink removes empty
directories; the other flags are ignored. linkat and renameat take
only `AT_FDCWD` or absolute paths, and fail with ENOSYS otherwise.

## EXIT STATUS

What the plain call returns; -1 and `errno` on failure.

### Errors

The errors of the plain call, and:

- **EBADF**: *dirfd* is not open.
- **ENOTDIR**: *dirfd* is not a directory.
- **ENOSYS**: linkat or renameat with a relative path and a real
  directory descriptor.

## STANDARDS

POSIX.1-2008 names, done in libc over the plain calls. These are not
what POSIX promises in every case, because the base applies to one
lookup only:

- openat with `O_CREAT` of a file that does not exist yet makes it
  relative to the working directory, not *dirfd*;
- fstatat that has to follow a symbolic link looks up the link's
  target from the working directory;
- the flags other than `AT_SYMLINK_NOFOLLOW` in fstatat are ignored;
- linkat and renameat do not take directory descriptors at all.

utimensat is in utime(2).

## BUGS

When the plain call fails before it looks the path up (an empty or
too long path, a bad address), the base stays set and the thread's
next lookup starts from *dirfd*.

## SEE ALSO

open(2), stat(2), mkdir(2), unlink(2), symlink(2), readlink(2), chown(2), chmod(2), access(2), link(2), rename(2), utime(2)
