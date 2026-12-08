# CHROOT(2)

## NAME

chroot - change the root directory

## SYNOPSIS

    #include <unistd.h>

    int chroot(char *path);

## DESCRIPTION

**chroot** makes the directory *path* the calling process's root
directory: from then on an absolute path, and an absolute symbolic
link, starts there, and `..` of that directory is the directory
itself, so no path leads above it. The root belongs to the process:
all its threads share it, fork(2) passes it to the child, execve(2)
keeps it. Only root (effective uid 0) may change it.

The working directory does not change. Its path, which the kernel
keeps as text from the root for getcwd(2), loses the new root's part:
after `chdir("/a/b"); chroot("/a")` getcwd gives `/b`. When the working
directory lies outside the new root, getcwd gives `/`, but relative
paths still start from the old directory; chroot(8) therefore changes
to the new `/` before it runs a command, and a program should too.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EPERM**: the effective uid is not 0.
- **ENOENT**: *path* does not exist or is empty.
- **ENOTDIR**: *path*, or a component of it, is not a directory.
- **EACCES**: no search permission on a directory of the path.
- **ENAMETOOLONG**: *path* is longer than 1023, or the working
  directory's new path would be.
- **EFAULT**: *path* is outside the process.

## STANDARDS

chroot was in POSIX until 2001 (SUSv2, legacy) and is in every Unix
system. As on them, it is no prison for root: a descriptor of a
directory outside, opened before (openat(2)), still leads there.
/proc (procfs) and /usr as trinix's base tree (/system/A or B) are
the real root's: under another root, directories named proc and usr
are ordinary ones, and `..` of /system/A or B is /system.

## SEE ALSO

chroot(8), chdir(2), getcwd(2), openat(2)
