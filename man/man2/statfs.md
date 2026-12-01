# STATFS(2)

## NAME

statfs, statvfs - file system space and inodes

## SYNOPSIS

    #include <sys/statvfs.h>

    int statvfs(char *path, struct statvfs *st);

    struct statvfs {
        unsigned long f_bsize, f_frsize;
        unsigned long f_blocks, f_bfree, f_bavail;
        unsigned long f_files, f_ffree, f_favail;
        unsigned long f_fsid, f_flag, f_namemax;
    };

    int _statfs(char *path, long *v);      /* the call, 59: five words */

## DESCRIPTION

**statvfs** describes the file system that holds *path*: how big its
blocks are and how many blocks and inodes it has and has free. trinix
has one disk file system, TFS on `/`, and this is what is reported
for any path that exists, under /proc too.

The kernel's call, statfs (59), stores five words at *v*:

| word | meaning | in struct statvfs |
|---|---|---|
| 0 | block size, in trytes on trivm (2187) and bytes on riscv64 (4096) | f_bsize, f_frsize |
| 1 | data blocks | f_blocks |
| 2 | free blocks | f_bfree, f_bavail |
| 3 | inodes | f_files |
| 4 | free inodes | f_ffree, f_favail |

libc's statvfs sets `f_namemax` to 26 and leaves `f_fsid` and `f_flag`
0, so a read-only root is not shown there (see remount(2)). The same
numbers are in the sysctls `fs.block_size`, `fs.blocks`,
`fs.free_blocks`, `fs.inodes` and `fs.free_inodes`.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **ENOENT**, **ENOTDIR**, **EACCES**: *path* cannot be looked up.
- **EFAULT**: *path* or *st* is outside the process, or *path* is
  longer than 255.

## STANDARDS

statvfs is POSIX.1; the units are trytes on trivm. There is no fstatvfs,
and the BSD and Linux statfs structure is not provided. f_namemax
says 26, but a name in TFS holds at most 23 chars.

## SEE ALSO

remount(2), stat(2), mount(8), sysctl(8)
