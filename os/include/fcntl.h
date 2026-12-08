#ifndef _FCNTL_H
#define _FCNTL_H
#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define O_CREAT 64
#define O_TRUNC 512
#define O_APPEND 1024
#define O_EXCL 128
#define O_NOCTTY 256
#define O_NONBLOCK 2048
#define O_DIRECTORY 65536
#define O_NOFOLLOW 131072
#define O_CLOEXEC 524288
#define AT_FDCWD (-100)
#define AT_SYMLINK_NOFOLLOW 256
#define AT_REMOVEDIR 512
#define AT_SYMLINK_FOLLOW 1024
#define AT_EACCESS 512
#define F_DUPFD 0
#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
#define FD_CLOEXEC 1
/* record locks (docs/OS.md "Record locks"): the values Linux uses */
#define F_GETLK 5
#define F_SETLK 6
#define F_SETLKW 7
#define F_CLOSEM 10        /* close all open descriptors >= fd */
#define F_RDLCK 0
#define F_WRLCK 1
#define F_UNLCK 2
#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#endif
struct flock {
    short l_type;       /* F_RDLCK, F_WRLCK, F_UNLCK */
    short l_whence;     /* SEEK_SET, SEEK_CUR, SEEK_END */
    long l_start;       /* off_t */
    long l_len;         /* 0: to the end of the file */
    long l_pid;         /* pid_t: F_GETLK's holder */
};
int fcntl(int fd, int cmd, ...);
int openat(int dirfd, char *path, int flags, ...);
int open(char *path, int flags, ...);
int creat(char *path, int mode);
#endif
