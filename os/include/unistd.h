#ifndef _UNISTD_H
#define _UNISTD_H
#include <stddef.h>
#include <sys/types.h>         /* pid_t, uid_t, off_t...: POSIX has unistd.h define them */
#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
void _exit(int code);
int fork(void);
long read(int fd, void *buf, size_t n);
long write(int fd, void *buf, size_t n);
int close(int fd);
int closefrom(int first);           /* close all open descriptors >= first */
int execv(char *path, char **argv);
int execve(char *path, char **argv, char **envp);
extern char **environ;
int execvp(char *file, char **argv);
int getpid(void);
int getpgid(int pid);
int getpgrp(void);
int execl(char *path, char *arg0, ...);
int execlp(char *file, char *arg0, ...);
int execle(char *path, char *arg0, ...);
int sethostname(char *name, long len);
int getgroups(int size, long *list);
int getppid(void);
void *sbrk(long n);
int msleep(long ms);
int usleep(long us);
unsigned sleep(unsigned sec);
int dup(int fd);
int dup2(int old, int new_);
int pipe(int *fds);
int chdir(char *path);
int unlink(char *path);
int rmdir(char *path);
long lseek(int fd, long off, int whence);
char *getcwd(char *buf, long n);
int setpgid(int pid, int pgid);
int tcsetpgrp(int fd, int pgid);
int tcgetpgrp(int fd);
int seteuid(int uid);
int setegid(int gid);
int setreuid(int r, int e);
int setregid(int r, int e);
int setresuid(long r, long e, long s);
int setresgid(long r, long e, long s);
char *getpass(const char *prompt);
int ttyname_r(int fd, char *buf, size_t n);
int isatty(int fd);
int getuid(void);
int geteuid(void);
int getgid(void);
int getegid(void);
int setuid(int uid);
int setgid(int gid);
int chown(char *path, int uid, int gid);
int gethostname(char *buf, long n);
int access(char *path, int mode);
int unlinkat(int dirfd, char *path, int flags);
int linkat(int ofd, char *old, int nfd, char *new_, int flags);
int symlinkat(char *target, int dirfd, char *path);
long readlinkat(int dirfd, char *path, char *buf, long n);
int fchownat(int dirfd, char *path, int uid, int gid, int flags);
int faccessat(int dirfd, char *path, int mode, int flags);
int fchown(int fd, int uid, int gid);
int lchown(char *path, int uid, int gid);
int fchdir(int fd);
char *getlogin(void);
char *ttyname(int fd);
int chroot(char *path);             /* root only; the cwd stays (docs/OS.md "chroot") */
int nice(int inc);                  /* the new nice value; lowering it is root's */
int setsid(void);
int getsid(int pid);
void sync(void);                    /* the disk image onto the host's disk (docs/OS.md "sync") */
int fsync(int fd);                  /* the same: the whole disk; EBADF, EINVAL for a pipe, socket or device */
int fdatasync(int fd);              /* fsync */
long pathconf(char *path, int name);
#define _SC_LOGIN_NAME_MAX 71
#define _SC_HOST_NAME_MAX 180
#define _SC_NPROCESSORS_CONF 83
#define _SC_NPROCESSORS_ONLN 84
#define _SC_ARG_MAX 0
#define _SC_CLK_TCK 2
#define _SC_OPEN_MAX 4
#define _PC_NAME_MAX 3
#define _PC_PATH_MAX 4
extern char *optarg;
extern int optind, opterr, optopt;
extern int optreset;                    /* BSD: 1 to start a new parse */
int getopt(int argc, char **argv, char *opts);
long sysconf(int name);
int getdtablesize(void);
#define _SC_PAGESIZE 30
#define _SC_PAGE_SIZE 30
int mkstemp(char *tmpl);
char *mkdtemp(char *tmpl);
int ftruncate(int fd, long len);
int truncate(char *path, long len);
#define F_OK 0
#define R_OK 4
#define W_OK 2
#define X_OK 1
int link(char *old, char *new_);
int symlink(char *target, char *path);
long readlink(char *path, char *buf, long n);
long uptime(void);
int poweroff(int code);                 /* power off (254: reboot); root only */
#define _CS_PATH 1
size_t confstr(int name, char *buf, size_t len);
#endif
