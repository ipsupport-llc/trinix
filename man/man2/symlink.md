# SYMLINK(2)

## NAME

symlink - make a symbolic link

## SYNOPSIS

    #include <unistd.h>

    int symlink(char *target, char *path);

## DESCRIPTION

**symlink** makes *path* a symbolic link whose content is the string
*target*. *target* is not looked up: it may name nothing yet. When a
later lookup meets the link, it goes on from *target*, relative to the
link's directory unless *target* starts with `/`. A lookup follows at
most 8 links in a chain.

The link has mode 0777, the effective uid and gid, and its size is the
length of *target*. Its permissions are not used.

The caller needs write and search permission on the directory of
*path*.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EEXIST**: *path* exists.
- **ENOENT**: *target* is empty, or a component of *path* does not
  exist.
- **ENOTDIR**: a component of *path* is not a directory.
- **EACCES**: no write or search permission on the directory.
- **ENAMETOOLONG**: a path is longer than 1023, or the name than 255.
- **ENOSPC**: no free inode or no room in the directory.
- **EROFS**: the root file system is read-only.
- **EFAULT**: a string is outside the process.

## STANDARDS

POSIX.1. The target may be up to 255 chars. symlinkat is in
openat(2).

## SEE ALSO

readlink(2), link(2), stat(2), unlink(2), openat(2)
