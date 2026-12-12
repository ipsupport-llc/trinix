# RENAME(2)

## NAME

rename - give a file another name

## SYNOPSIS

    #include <stdio.h>

    int rename(char *old, char *new_);

## DESCRIPTION

**rename** moves the directory entry *old* to *new_*, in the same
directory or another one. The file itself is not copied. Neither
path's last component is followed, so a symbolic link is renamed
itself.

If *old* and *new_* are the same file (the same name, or two links of
one file), rename does nothing and returns 0. Otherwise, if *new_*
names a file already, that file is unlinked first and the rename is
then made. A directory cannot replace anything, nor be
replaced. When a directory moves to another parent, its `..` entry and
both parents' link counts are updated.

The caller needs search permission on both directories and write
permission on both: the directory of *old* and that of *new_*.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **ENOENT**: *old* does not exist, the directory of *new_* does not,
  or either path is empty.
- **ENOTDIR**: a component of the path of *new_*'s directory is not a
  directory.
- **EEXIST**: *new_* exists and either it or *old* is a directory.
- **EINVAL**: *old* ends in `.` or `..`, or a directory would move
  into itself.
- **EACCES**: no write permission on a parent directory, or no search
  permission on a directory of a path.
- **ENAMETOOLONG**: a path is longer than 1023, or the new name than 255.
- **ENOSPC**: no room for the new entry.
- **EROFS**: the root file system is read-only.
- **EFAULT**: a path is outside the process.

## STANDARDS

POSIX.1, with these differences. Replacing *new_* is two steps, an
unlink and then the rename, so it is not atomic: a crash between them
loses the name. A directory never replaces an empty one (EEXIST). The
check against moving a directory below itself looks only one level
down. renameat is in openat(2).

## SEE ALSO

link(2), unlink(2), openat(2)
