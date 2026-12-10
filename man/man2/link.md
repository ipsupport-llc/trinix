# LINK(2)

## NAME

link - make a hard link

## SYNOPSIS

    #include <unistd.h>

    int link(char *old, char *new_);

## DESCRIPTION

**link** makes *new_* a second name for the file *old*, and raises the
file's link count. Both names are equal: the file goes when the last
name is unlinked and it is not open. If *old* is a symbolic link, the
file it points to is linked. Directories cannot be linked.

The caller needs write permission on the directory of *new_*. The file
system is one disk, so the two names are always on the same one.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **ENOENT**: *old* does not exist, the directory of *new_* does not,
  or a path is empty.
- **EEXIST**: *new_* exists.
- **EPERM**: *old* is a directory.
- **EACCES**: no write permission on the directory of *new_*, or it is
  in /proc.
- **ENAMETOOLONG**: a path is longer than 1023, or the new name than 255.
- **ENOSPC**: no room for the entry.
- **EROFS**: the root file system is read-only.
- **EFAULT**: a path is outside the process.

## STANDARDS

POSIX.1. A symbolic link *old* is followed, as POSIX leaves to the
system. linkat is in openat(2).

## SEE ALSO

symlink(2), unlink(2), rename(2), stat(2), openat(2)
