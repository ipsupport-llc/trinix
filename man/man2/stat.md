# STAT(2)

## NAME

stat, fstat, lstat - the attributes of a file

## SYNOPSIS

    #include <sys/stat.h>

    int stat(char *path, struct stat *st);
    int fstat(int fd, struct stat *st);
    int lstat(char *path, struct stat *st);

## DESCRIPTION

These calls fill *st* with what the inode says about a file: **stat**
for the file *path* names, following symbolic links; **lstat** for
*path* itself, so a link describes the link; **fstat** for the file
open on *fd*. No permission on the file is needed, only search
permission on the directories on the way.

The kernel gives nine words, in this order:

| word | field | in struct stat |
|---|---|---|
| 0 | device, always 1 | st_dev |
| 1 | inode number | st_ino |
| 2 | type: 1 directory, 2 file, 3 device, 4 pipe, 5 symbolic link, 6 socket | st_type, and the S_IFMT bits of st_mode |
| 3 | link count | st_nlink |
| 4 | size, in trytes on trivm (bytes on riscv64) | st_size |
| 5 | time of the last change of the data, seconds since 1970 | st_mtim, and st_atim and st_ctim too |
| 6 | permission bits, with setuid 04000, setgid 02000, sticky 01000 | the low bits of st_mode |
| 7 | owner | st_uid |
| 8 | group | st_gid |

libc turns them into the POSIX `struct stat`: st_mode gets the file
type bits (S_IFDIR, S_IFREG, S_IFCHR, S_IFIFO, S_IFLNK, S_IFSOCK),
st_blksize is 2187 and st_blocks the size in 2187-unit blocks.
st_type keeps the kernel's type number (T_DIR, T_FILE, T_DEV, T_FIFO,
T_SYMLINK).

**fstat** of a pipe gives type 4, of a socket type 6; either has mode
0600, size 0 and the caller's uid and gid.

The kernel has calls for fstat (17) and lstat (33). **stat** is libc:
it calls lstat, and while the answer is a symbolic link it reads the
link and calls lstat on its target, up to 8 times.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **ENOENT**: the file does not exist, *path* is empty, or the lookup
  failed for another reason (no search permission, a component that
  is not a directory).
- **ENAMETOOLONG**: *path* is longer than 1023.
- **EBADF**: (fstat) *fd* is not open.
- **EFAULT**: *path* or *st* is outside the process.

## STANDARDS

POSIX.1, with these differences. Every failed lookup is reported as
ENOENT, where POSIX has ENOTDIR, EACCES or ELOOP. A file has one time: st_atime,
st_mtime and st_ctime are all the time of the last write, in whole
seconds. st_rdev is 0, so a device's numbers are not shown, and st_dev
is always 1. A chain of more than 8 symbolic links is not an error to
stat: it succeeds with the attributes of the last link it read. st_blksize is 2187
on both machines. fstatat is in openat(2).

## SEE ALSO

chmod(2), chown(2), utime(2), access(2), readlink(2), statfs(2), openat(2)
