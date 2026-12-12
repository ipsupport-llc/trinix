/* unix2.c - more POSIX: select, pseudo-terminals, ids, limits, and
 * odds and ends that dropbear and other ports need. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#include <dirent.h>
#include <termios.h>
#include <signal.h>
#include <pty.h>
#include <utime.h>
#include <sys/stat.h>
#include <sys/select.h>
#include <sys/resource.h>
#include <sys/uio.h>
#include <sys/ioctl.h>

int setresuid(long r, long e, long s);
int setresgid(long r, long e, long s);
int _corelimit(long on);
int _rlimit(long res, const struct rlimit *nw, struct rlimit *old);
int _ioctl(int fd, long req, void *arg);

/* ---- select over poll ---- */

void __fd_zero(fd_set *s) { memset(s, 0, sizeof *s); }

int select(int n, fd_set *r, fd_set *w, fd_set *e, struct timeval *tv)
{
    struct pollfd small[64], *p = small;
    int k = 0;
    if (n < 0 || n > FD_SETSIZE) { errno = EINVAL; return -1; }
    for (int fd = 0; fd < n; fd++)               /* the descriptors asked about */
        if ((r && FD_ISSET(fd, r)) || (w && FD_ISSET(fd, w)) || (e && FD_ISSET(fd, e))) k++;
    if (k > 64 && !(p = malloc(k * sizeof(struct pollfd)))) return -1;
    k = 0;
    for (int fd = 0; fd < n; fd++) {
        short ev = 0;
        if (r && FD_ISSET(fd, r)) ev |= POLLIN;
        if (w && FD_ISSET(fd, w)) ev |= POLLOUT;
        if (!ev && !(e && FD_ISSET(fd, e))) continue;
        p[k].fd = fd;
        p[k].events = ev;
        p[k].revents = 0;
        k++;
    }
    long ms = tv ? tv->tv_sec * 1000 + (tv->tv_usec + 999) / 1000 : -1;
    int got = poll(p, k, ms);
    if (got < 0) { if (p != small) free(p); return -1; }
    if (r) __fd_zero(r);
    if (w) __fd_zero(w);
    if (e) __fd_zero(e);
    int count = 0;
    for (int i = 0; i < k; i++) {
        int fd = p[i].fd, re = p[i].revents;
        if (re & POLLNVAL) { if (p != small) free(p); errno = EBADF; return -1; }
        /* hangup and errors make a descriptor readable (the read says what happened) */
        if (r && (p[i].events & POLLIN) && (re & (POLLIN | POLLHUP | POLLERR))) { FD_SET(fd, r); count++; }
        if (w && (p[i].events & POLLOUT) && (re & (POLLOUT | POLLERR))) { FD_SET(fd, w); count++; }
    }
    if (tv) tv->tv_sec = tv->tv_usec = 0;
    if (p != small) free(p);
    return count;
}

/* ---- pseudo-terminals (docs/OS.md) ---- */

int openpty(int *master, int *slave, char *name, const struct termios *t, const struct winsize *ws)
{
    char path[32];
    for (int i = 0; i < 64; i++) {
        snprintf(path, sizeof path, "/dev/pty%d", i);
        int m = open(path, O_RDWR | O_NOCTTY);
        if (m < 0) {
            if (errno == EBUSY) continue;
            break;                          /* no more of them */
        }
        snprintf(path, sizeof path, "/dev/pts/%d", i);
        int s = open(path, O_RDWR | O_NOCTTY);
        if (s < 0) { close(m); return -1; }
        if (name) strcpy(name, path);
        if (t) tcsetattr(s, TCSANOW, (struct termios *)t);
        if (ws) ioctl(s, TIOCSWINSZ, ws);
        *master = m;
        *slave = s;
        return 0;
    }
    errno = ENOENT;
    return -1;
}

/* make fd the caller's controlling terminal and stdin/out/err */
int login_tty(int fd)
{
    setsid();
    if (ioctl(fd, TIOCSCTTY, 0) < 0) return -1;
    dup2(fd, 0);
    dup2(fd, 1);
    dup2(fd, 2);
    if (fd > 2) close(fd);
    return 0;
}

static int find_dev(char *dir, struct stat *want, char *out)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    struct stat st;
    if (!d) return 0;
    while ((e = readdir(d))) {
        snprintf(out, 64, "%s/%s", dir, e->d_name);
        if (stat(out, &st) == 0 && st.st_ino == want->st_ino && S_ISCHR(st.st_mode)) {
            closedir(d);
            return 1;
        }
    }
    closedir(d);
    return 0;
}

char *ttyname(int fd)
{
    static char name[64];
    struct stat st;
    if (!isatty(fd) || fstat(fd, &st) < 0) { errno = ENOTTY; return 0; }
    if (find_dev("/dev/pts", &st, name) || find_dev("/dev", &st, name)) return name;
    errno = ENOTTY;
    return 0;
}

int ttyname_r(int fd, char *buf, size_t n)
{
    char *s = ttyname(fd);
    if (!s) return errno;
    if (strlen(s) >= n) return ERANGE;
    strcpy(buf, s);
    return 0;
}

int tcgetpgrp(int fd)
{
    long pg;                           /* the kernel writes a word */
    if (_ioctl(fd, TIOCGPGRP, &pg) < 0) return -1;
    return (int)pg;
}

/* ---- ids ---- */

int seteuid(int e) { return setresuid(-1, e, -1); }
int setegid(int e) { return setresgid(-1, e, -1); }
int setreuid(int r, int e) { return setresuid(r, e, -1); }
int setregid(int r, int e) { return setresgid(r, e, -1); }

/* the kernel checks permissions with the effective gid only; libc's
 * getgroups() reads /etc/group, so there is no list to set */
int initgroups(const char *user, long gid) { return 0; }
int setgroups(size_t n, const long *list) { return getuid() == 0 && geteuid() == 0 ? 0 : (errno = EPERM, -1); }

/* ---- limits ---- */

/* RLIMIT_NOFILE and RLIMIT_CORE are the kernel's (docs/OS.md "Limits";
 * a core limit is on or off); the others read as unlimited and setting
 * them does nothing */
int getrlimit(int res, struct rlimit *r)
{
    if (res == RLIMIT_CORE || res == RLIMIT_NOFILE) return _rlimit(res, 0, r) < 0 ? -1 : 0;
    if (res < 0 || res >= RLIM_NLIMITS) { errno = EINVAL; return -1; }
    r->rlim_cur = r->rlim_max = RLIM_INFINITY;
    return 0;
}

int setrlimit(int res, const struct rlimit *r)
{
    if (res == RLIMIT_CORE || res == RLIMIT_NOFILE) return _rlimit(res, r, 0) < 0 ? -1 : 0;
    if (res < 0 || res >= RLIM_NLIMITS) { errno = EINVAL; return -1; }
    return 0;
}

/* the soft RLIMIT_NOFILE: sysconf(_SC_OPEN_MAX), getdtablesize() */
int getdtablesize(void)
{
    struct rlimit r;
    return getrlimit(RLIMIT_NOFILE, &r) < 0 ? 256 : (int)r.rlim_cur;
}

/* ---- odds and ends ---- */

/* read a line from /dev/tty (else stdin) with echo off */
char *getpass(const char *prompt)
{
    static char buf[129];
    struct termios old, t;
    int fd = open("/dev/tty", O_RDWR | O_NOCTTY), own = fd >= 0, n = 0, echo_off = 0;
    if (!own) fd = 0;
    if (tcgetattr(fd, &old) == 0) {
        t = old;
        t.c_lflag &= ~ECHO;
        echo_off = tcsetattr(fd, TCSAFLUSH, &t) == 0;
    }
    write(own ? fd : 2, prompt, strlen(prompt));
    char c;
    while (read(fd, &c, 1) == 1 && c != '\n' && c != '\r')
        if (n < 128) buf[n++] = c;
    buf[n] = 0;
    if (echo_off) tcsetattr(fd, TCSAFLUSH, &old);
    write(own ? fd : 2, "\n", 1);
    if (own) close(fd);
    return buf;
}

extern char **environ;
int clearenv(void)
{
    environ = calloc(1, sizeof(char *));
    return 0;
}

int vasprintf(char **out, const char *fmt, va_list ap)
{
    va_list aq;
    va_copy(aq, ap);
    int n = vsnprintf(0, 0, (char *)fmt, aq);
    va_end(aq);
    if (n < 0 || !(*out = malloc(n + 1))) return -1;
    return vsnprintf(*out, n + 1, (char *)fmt, ap);
}

int asprintf(char **out, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vasprintf(out, fmt, ap);
    va_end(ap);
    return n;
}

int utimes(const char *path, const struct timeval *tv)
{
    struct utimbuf u;
    if (!tv) return utime((char *)path, 0);
    u.actime = tv[0].tv_sec;
    u.modtime = tv[1].tv_sec;
    return utime((char *)path, &u);
}

ssize_t readv(int fd, const struct iovec *iov, int n)
{
    ssize_t done = 0;
    for (int i = 0; i < n; i++) {
        ssize_t r = read(fd, iov[i].iov_base, iov[i].iov_len);
        if (r < 0) return done ? done : -1;
        done += r;
        if ((size_t)r < iov[i].iov_len) break;
    }
    return done;
}

ssize_t writev(int fd, const struct iovec *iov, int n)
{
    ssize_t done = 0;
    for (int i = 0; i < n; i++) {
        ssize_t r = write(fd, iov[i].iov_base, iov[i].iov_len);
        if (r < 0) return done ? done : -1;
        done += r;
        if ((size_t)r < iov[i].iov_len) break;
    }
    return done;
}

int usleep(long us)
{
    long left = msleep((us + 999) / 1000);
    if (left > 0) errno = EINTR;        /* a caught signal ended it early */
    return left == 0 ? 0 : -1;
}

/* mount(2), unmount(2), remount: syscall 60 (<sys/mount.h>) */
#include <sys/mount.h>
long _mount60(const char *path, long flags, const char *dev);
int mount(const char *dev, const char *dir, int flags) { return (int)_mount60(dir, 2 | (flags & MNT_RDONLY), dev); }
int unmount(const char *dir, int flags) { return (int)_mount60(dir, 4 | (flags & MNT_FORCE), 0); }
int remount(char *dir, int readonly) { return (int)_mount60(dir, readonly ? MNT_RDONLY : 0, 0); }
