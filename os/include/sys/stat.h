#ifndef _SYS_STAT_H
#define _SYS_STAT_H
#include <sys/types.h>
#include <time.h>
/* POSIX layout; st_type is trinix's own file type (T_DIR ...) */
struct stat {
    dev_t st_dev;
    ino_t st_ino;
    mode_t st_mode;
    nlink_t st_nlink;
    uid_t st_uid;
    gid_t st_gid;
    dev_t st_rdev;
    off_t st_size;
    blksize_t st_blksize;
    blkcnt_t st_blocks;
    struct timespec st_atim, st_mtim, st_ctim;
    long st_type;
};
#define st_atime st_atim.tv_sec
#define st_mtime st_mtim.tv_sec
#define st_ctime st_ctim.tv_sec
#define T_DIR 1
#define T_FILE 2
#define T_DEV 3
#define T_FIFO 4
#define T_SYMLINK 5
#define S_IFMT 0170000
#define S_IFSOCK 0140000
#define S_IFLNK 0120000
#define S_IFREG 0100000
#define S_IFBLK 0060000
#define S_IFDIR 0040000
#define S_IFCHR 0020000
#define S_IFIFO 0010000
#define S_ISUID 04000
#define S_ISGID 02000
#define S_ISVTX 01000
#define S_IRWXU 0700
#define S_IRUSR 0400
#define S_IREAD S_IRUSR             /* old BSD names */
#define S_IWRITE S_IWUSR
#define S_IEXEC S_IXUSR
#define S_IWUSR 0200
#define S_IXUSR 0100
#define S_IRWXG 070
#define S_IRGRP 040
#define S_IWGRP 020
#define S_IXGRP 010
#define S_IRWXO 07
#define S_IROTH 04
#define S_IWOTH 02
#define S_IXOTH 01
#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)
#define S_ISLNK(m) (((m) & S_IFMT) == S_IFLNK)
#define S_ISCHR(m) (((m) & S_IFMT) == S_IFCHR)
#define S_ISBLK(m) (((m) & S_IFMT) == S_IFBLK)
#define S_ISFIFO(m) (((m) & S_IFMT) == S_IFIFO)
#define S_ISSOCK(m) (((m) & S_IFMT) == S_IFSOCK)
#define UTIME_NOW (-1)
#define UTIME_OMIT (-2)
int stat(char *path, struct stat *st);
int fstat(int fd, struct stat *st);
int lstat(char *path, struct stat *st);
int mkdir(char *path, long mode);
int chmod(char *path, long mode);
int fchmod(int fd, long mode);
long umask(long mask);
int mkfifo(char *path, long mode);
/* mknod: S_IFIFO (a named pipe), or S_IFCHR for root with dev =
 * makedev(major, minor), minor below 81; other types fail with EINVAL */
int mknod(char *path, long mode, long dev);
int utimensat(int dirfd, char *path, struct timespec *t, int flags);
int futimens(int fd, struct timespec *t);
int fstatat(int dirfd, char *path, struct stat *st, int flags);
int mkdirat(int dirfd, char *path, long mode);
int fchmodat(int dirfd, char *path, long mode, int flags);
#define AT_FDCWD (-100)
#define AT_SYMLINK_NOFOLLOW 256
#endif
