/* unix.c - POSIX-flavoured wrappers over the raw system calls. */
#include <unistd.h>
#include <fcntl.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <stdarg.h>

int _getcwd(char *buf, long n);
long _write(int fd, void *buf, long n);
int _open(char *path, int flags, long mode);
int _access(char *path, int mode);
long _ioctl(int fd, long req, void *arg);

int open(char *path, int flags, ...)
{
    long mode = 0;
    if (flags & O_CREAT) {             /* the mode, an int after promotion */
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, int);
        va_end(ap);
    }
    return _open(path, flags, mode);
}

/* write everything: a pipe may accept only part of a request */
long write(int fd, void *buf, size_t n)
{
    long done = 0;
    while (done < n) {
        long r = _write(fd, (char *)buf + done, n - done);
        if (r < 0) return done ? done : -1;
        if (r == 0) break;
        done += r;
    }
    return done;
}
int _tcsetpgrp(int pgid, int fd);

char *getcwd(char *buf, long n) { return _getcwd(buf, n) < 0 ? 0 : buf; }
int tcsetpgrp(int fd, int pgid) { return _tcsetpgrp(pgid, fd); }
int creat(char *path, int mode) { return open(path, O_WRONLY | O_CREAT | O_TRUNC, mode); }
int rmdir(char *path) { return unlink(path); }
/* the seconds not slept when a caught signal ends it early */
unsigned sleep(unsigned sec)
{
    long left = msleep((long)sec * 1000);
    return left > 0 ? (unsigned)((left + 999) / 1000) : 0;
}

int isatty(int fd)
{
    struct termios t;
    return _ioctl(fd, TCGETS, &t) == 0;
}

int stat(char *path, struct stat *st)
{
    /* lstat, following a symlink by hand keeps stat working on files
     * the caller may not read (open would need read permission) */
    char buf[256];
    int hops = 0;
    if (lstat(path, st) < 0) return -1;
    while (S_ISLNK(st->st_mode) && hops++ < 8) {
        long n = readlink(path, buf, sizeof buf - 1);
        if (n < 0) return -1;
        buf[n] = 0;
        if (buf[0] != '/') {
            char tmp[256];
            char *sl = strrchr(path, '/');
            if (sl) snprintf(tmp, sizeof tmp, "%.*s/%s", (int)(sl - path), path, buf);
            else snprintf(tmp, sizeof tmp, "%s", buf);
            strcpy(buf, tmp);
        }
        static char hop[256];
        strcpy(hop, buf);
        path = hop;
        if (lstat(path, st) < 0) return -1;
    }
    return 0;
}

/* The kernel reports a child's end as its exit code, or as -signal
 * (-(signal + 128) when a core was dumped). wait and waitpid give the
 * POSIX encoding: exit code << 8, or signal | 0200 for a core. */
int _wait(int *status);

static int posix_status(int raw)
{
    if (raw >= 0) return (raw % 256) * 256;
    int sig = -raw, core = sig >= 128;
    if (core) sig -= 128;
    return sig + (core ? 128 : 0);
}

int wait(int *status)
{
    int raw, p = _wait(&raw);
    if (p > 0 && status) *status = posix_status(raw);
    return p;
}

/* waitpid: the kernel's call 85 gives POSIX's status itself. A kernel
 * without it (ENOSYS: an older system running a newer program) has only
 * wait for any child; then a given pid's is found by reaping the others
 * into a small stash, and stops are never reported. */
int _waitpid(int pid, int *status, int options);
int _waitopt(int *status, int options);
static int stash_pid[16], stash_st[16], nstash;

static int waitpid_old(int pid, int *status, int options)
{
    for (int i = 0; i < nstash; i++)
        if (pid <= 0 || stash_pid[i] == pid) {
            int p = stash_pid[i];
            if (status) *status = stash_st[i];
            stash_pid[i] = stash_pid[--nstash];
            stash_st[i] = stash_st[nstash];
            return p;
        }
    for (;;) {
        int st, p = (options & WNOHANG) ? _waitopt(&st, 1) : _wait(&st);
        if (p > 0) st = posix_status(st);
        if (p <= 0) return p;
        if (pid <= 0 || p == pid) { if (status) *status = st; return p; }
        if (nstash < 16) { stash_pid[nstash] = p; stash_st[nstash] = st; nstash++; }
    }
}

int waitpid(int pid, int *status, int options)
{
    static int old;
    if (!old) {
        int r = _waitpid(pid, status, options);
        if (r >= 0 || errno != ENOSYS) return r;
        old = 1;
    }
    return waitpid_old(pid, status, options);
}

char **environ;
static int env_owned;            /* environ was copied to the heap */

int execv(char *path, char **argv) { return execve(path, argv, environ); }

int execvp(char *file, char **argv)
{
    char path[256];
    if (strchr(file, '/')) return execv(file, argv);
    char *p = getenv("PATH");
    if (!p || !*p) p = "/bin:/usr/bin";
    while (*p) {
        int n = 0;
        while (p[n] && p[n] != ':') n++;
        snprintf(path, sizeof path, "%.*s/%s", n, p, file);
        execv(path, argv);
        if (errno != ENOENT) return -1;
        p += n;
        if (*p == ':') p++;
    }
    return -1;
}

char *getenv(char *name)
{
    int n = (int)strlen(name);
    if (!environ) return 0;
    for (char **e = environ; *e; e++)
        if (!strncmp(*e, name, n) && (*e)[n] == '=') return *e + n + 1;
    return 0;
}

static int env_count(void)
{
    int n = 0;
    if (environ) while (environ[n]) n++;
    return n;
}

static void own_env(void)
{
    if (env_owned) return;
    int n = env_count();
    char **e = malloc((n + 1) * sizeof(char *));
    for (int i = 0; i < n; i++) e[i] = environ[i];
    e[n] = 0;
    environ = e;
    env_owned = 1;
}

int unsetenv(char *name)
{
    int n = (int)strlen(name);
    own_env();
    for (int i = 0; environ[i]; i++)
        if (!strncmp(environ[i], name, n) && environ[i][n] == '=') {
            for (int j = i; environ[j]; j++) environ[j] = environ[j + 1];
            i--;
        }
    return 0;
}

int setenv(char *name, char *value, int overwrite)
{
    if (!name || !*name || strchr(name, '=')) { errno = EINVAL; return -1; }
    if (getenv(name) && !overwrite) return 0;
    own_env();
    unsetenv(name);
    char *s = malloc(strlen(name) + strlen(value) + 2);
    sprintf(s, "%s=%s", name, value);
    int n = env_count();
    char **e = malloc((n + 2) * sizeof(char *));
    for (int i = 0; i < n; i++) e[i] = environ[i];
    e[n] = s;
    e[n + 1] = 0;
    free(environ);
    environ = e;
    return 0;
}

int putenv(char *s)
{
    char name[128];
    char *eq = strchr(s, '=');
    if (!eq || eq - s >= 128) { errno = EINVAL; return -1; }
    memcpy(name, s, eq - s);
    name[eq - s] = 0;
    return setenv(name, eq + 1, 1);
}

DIR *opendir(char *path)
{
    struct stat st;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    if (fstat(fd, &st) < 0 || st.st_type != T_DIR) { close(fd); errno = ENOTDIR; return 0; }
    DIR *d = malloc(sizeof(DIR));
    d->fd = fd;
    return d;
}

struct dirent *readdir(DIR *d)
{
    /* an entry on the disk: the inode number (a word), then the name,
     * NUL-padded to whole words (258 trytes on trivm, 256 bytes on riscv64) */
    char e[sizeof(long) + NAME_MAX + sizeof(long)];
    long n = (long)sizeof(long) + (NAME_MAX + (long)sizeof(long)) / (long)sizeof(long) * (long)sizeof(long);
    for (;;) {
        if (read(d->fd, e, n) != n) return 0;
        memcpy(&d->ent.d_ino, e, sizeof(long));
        if (!d->ent.d_ino) continue;
        memcpy(d->ent.d_name, e + sizeof(long), NAME_MAX);
        d->ent.d_name[NAME_MAX] = 0;
        return &d->ent;
    }
}

int closedir(DIR *d)
{
    close(d->fd);
    free(d);
    return 0;
}

void __assert_fail(char *expr, char *file, int line)
{
    fprintf(stderr, "assertion failed: %s (%s:%d)\n", expr, file, line);
    abort();
}

int ioctl(int fd, long req, ...)
{
    va_list ap;
    va_start(ap, req);
    void *arg = va_arg(ap, void *);
    va_end(ap);
    return (int)_ioctl(fd, req, arg);
}

int tcgetattr(int fd, struct termios *t) { return (int)_ioctl(fd, TCGETS, t); }

int tcsetattr(int fd, int when, struct termios *t)
{
    return (int)_ioctl(fd, when == TCSAFLUSH ? TCSETSF : when == TCSADRAIN ? TCSETSW : TCSETS, t);
}

void cfmakeraw(struct termios *t)
{
    t->c_iflag &= ~(IGNCR | INLCR | ICRNL | IXON | ISTRIP | BRKINT);
    t->c_oflag &= ~OPOST;
    t->c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    t->c_cflag |= CS8;
    t->c_cc[VMIN] = 1;
    t->c_cc[VTIME] = 0;
}

/* the console has no line speed: report 38400 and accept any. The
 * speed is c_cflag's low four bits, 0..15 even for a negative c_cflag
 * (one set from anything, as stty -g's operand) */
speed_t cfgetispeed(struct termios *t)
{
    long s = t->c_cflag % 16;
    if (s < 0) s += 16;
    return s ? s : B38400;
}
speed_t cfgetospeed(struct termios *t) { return cfgetispeed(t); }
int cfsetispeed(struct termios *t, speed_t s) { t->c_cflag = t->c_cflag - t->c_cflag % 16 + s % 16; return 0; }
int cfsetospeed(struct termios *t, speed_t s) { return cfsetispeed(t, s); }

int tcflush(int fd, int queue)
{
    struct termios t;
    if (tcgetattr(fd, &t) < 0) return -1;
    if (queue == TCOFLUSH) return 0;          /* output is never queued */
    return (int)_ioctl(fd, TCSETSF, &t);      /* drops pending input */
}

int tcdrain(int fd) { (void)fd; return 0; }
int tcflow(int fd, int action) { (void)fd; (void)action; return 0; }
int tcsendbreak(int fd, int duration) { (void)fd; (void)duration; return 0; }

int access(char *path, int mode) { return _access(path, mode); }
