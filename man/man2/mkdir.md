# MKDIR(2)

## NAME

mkdir - make a directory

## SYNOPSIS

    #include <sys/stat.h>

    int mkdir(char *path, long mode);

## DESCRIPTION

**mkdir** makes the directory *path*, with the entries `.` and `..`,
the permission bits *mode* less the umask, the effective uid as its
owner and the effective gid as its group. A *mode* of 0 or less gives
0777 less the umask.

The caller needs write and search permission on the parent directory.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EEXIST**: *path* exists.
- **ENOENT**: a component of the path does not exist, or *path* is
  empty.
- **ENOTDIR**: a component of the path is not a directory.
- **EACCES**: no write or search permission on the parent, or the
  parent is in /proc.
- **ENAMETOOLONG**: the path is longer than 1023, or the name than 255.
- **ENOSPC**: no free inode, or no room for the entry.
- **EROFS**: the root file system is read-only.
- **EFAULT**: *path* is outside the process.

## STANDARDS

POSIX.1, except that a *mode* of 0 means 0777. The new directory's
group is the effective gid, never the parent's. mkdirat is in
openat(2).

## SEE ALSO

unlink(2), chdir(2), umask(2), stat(2), openat(2)
