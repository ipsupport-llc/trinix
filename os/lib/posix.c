/* posix.c - POSIX odds and ends for ported programs: stat in the POSIX
 * layout, libgen, strings, fnmatch, uname, times, utime, tsearch,
 * popen and friends. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <time.h>
#include <limits.h>
#include <sys/event.h>
#include <time.h>
#include <trinix.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/utsname.h>
#include <sys/times.h>
#include <sys/resource.h>
#include <utime.h>
#include <fnmatch.h>
#include <search.h>
#include <sys/statvfs.h>
int _statfs(char *path, long *v);
#include <stdarg.h>
#include <pwd.h>

/* ---- stat: the kernel returns dev ino type nlink size mtime mode uid gid ---- */
int _fstat(int fd, long *k);
int _lstat(char *path, long *k);
int _stat(char *path, long *k);
int _utime(char *path, long mtime);
int _futimens(int fd, long mtime);
int _fchmod(int fd, long mode);

static long typebits(long t)
{
    return t == T_DIR ? S_IFDIR : t == T_DEV ? S_IFCHR : t == T_FIFO ? S_IFIFO : t == 6 ? S_IFSOCK :
           t == T_SYMLINK ? S_IFLNK : S_IFREG;
}

static void conv(long *k, struct stat *st)
{
    memset(st, 0, sizeof *st);
    st->st_dev = k[0];
    st->st_ino = k[1];
    st->st_type = k[2];
    st->st_nlink = k[3];
    st->st_size = k[2] == T_DEV ? 0 : k[4];
    st->st_rdev = k[2] == T_DEV ? k[4] : 0;   /* makedev(major, minor): the kernel puts it there */
    st->st_mtim.tv_sec = k[5];
    st->st_atim.tv_sec = k[5];
    st->st_ctim.tv_sec = k[5];
    st->st_mode = typebits(k[2]) + k[6] % 4096;
    st->st_uid = k[7];
    st->st_gid = k[8];
    st->st_blksize = 2187;
    st->st_blocks = (st->st_size + 2186) / 2187;
}

int fstat(int fd, struct stat *st)
{
    long k[9];
    if (_fstat(fd, k) < 0) return -1;
    conv(k, st);
    return 0;
}

int lstat(char *path, struct stat *st)
{
    long k[9];
    if (_lstat(path, k) < 0) return -1;
    conv(k, st);
    return 0;
}

/* the kernel follows the links (one lookup: fstatat's base holds for
 * all of it), and no read permission is needed, as for lstat */
int stat(char *path, struct stat *st)
{
    long k[9];
    if (_stat(path, k) < 0) return -1;
    conv(k, st);
    return 0;
}

int fchmod(int fd, long mode) { return _fchmod(fd, mode); }
/* mknod is a system call (os/kernel/fifo.c): FIFOs, and devices for root */
int mkfifo(char *path, long mode) { return mknod(path, S_IFIFO + mode % 4096, 0); }

int utime(char *path, struct utimbuf *t) { return _utime(path, t ? t->modtime : -1); }

int utimensat(int dirfd, char *path, struct timespec *t, int flags)
{
    long m = -1;
    if (t && t[1].tv_nsec != UTIME_NOW) {
        if (t[1].tv_nsec == UTIME_OMIT) return 0;
        m = t[1].tv_sec;
    }
    return _utime(path, m);
}

int futimens(int fd, struct timespec *t)
{
    long m = -1;
    if (t && t[1].tv_nsec != UTIME_NOW) {
        if (t[1].tv_nsec == UTIME_OMIT) return 0;
        m = t[1].tv_sec;
    }
    return _futimens(fd, m);
}

/* ---- strings ---- */

int strcasecmp(const char *a, const char *b)
{
    while (*a && tolower(*a) == tolower(*b)) { a++; b++; }
    return tolower(*a) - tolower(*b);
}

int strncasecmp(const char *a, const char *b, size_t n)
{
    while (n > 0 && *a && tolower(*a) == tolower(*b)) { a++; b++; n--; }
    return n ? tolower(*a) - tolower(*b) : 0;
}

/* ---- fnmatch ---- */

int fnmatch(char *p, char *s, int flags)
{
    char *s0 = s;
    for (; *p; p++, s++) {
        if ((flags & FNM_PERIOD) && *s == '.' && (s == s0 || ((flags & FNM_PATHNAME) && s[-1] == '/')) && *p != '.')
            return FNM_NOMATCH;
        if (*p == '*') {
            while (p[1] == '*') p++;
            for (;; s++) {
                if (!fnmatch(p + 1, s, flags & ~FNM_PERIOD)) return 0;
                if (!*s || ((flags & FNM_PATHNAME) && *s == '/')) return FNM_NOMATCH;
            }
        }
        if (!*s) return FNM_NOMATCH;
        if ((flags & FNM_PATHNAME) && *s == '/' && *p != '/') return FNM_NOMATCH;
        if (*p == '?') continue;
        if (*p == '[') {
            int neg = p[1] == '!' || p[1] == '^', ok = 0;
            char *q = p + 1 + neg;
            for (; *q && (*q != ']' || q == p + 1 + neg); q++) {
                if (q[1] == '-' && q[2] && q[2] != ']') { if (*s >= *q && *s <= q[2]) ok = 1; q += 2; }
                else if (*q == *s) ok = 1;
            }
            if (!*q) { if (*p != *s) return FNM_NOMATCH; continue; }
            if (ok == neg) return FNM_NOMATCH;
            p = q;
            continue;
        }
        if (*p == '\\' && !(flags & FNM_NOESCAPE) && p[1]) p++;
        if (*p != *s) return FNM_NOMATCH;
    }
    return *s ? FNM_NOMATCH : 0;
}

/* ---- system information ---- */

int uname(struct utsname *u)
{
    memset(u, 0, sizeof *u);
    strcpy(u->sysname, "trinix");
    gethostname(u->nodename, 64);
    strcpy(u->release, "unknown");   /* /proc/version below has it */
    strcpy(u->version, "#0");
    /* the machine libc was built for (make buildworld TARGET=...) */
#if defined(__trivm__)
    strcpy(u->machine, "trivm");
#elif defined(__riscv) && __riscv_xlen == 64
    strcpy(u->machine, "riscv64");
#elif defined(__x86_64__)
    strcpy(u->machine, "x86_64");
#else
    strcpy(u->machine, "unknown");
#endif
    /* "trinix version 0.1 (compiler) #41 a693062 Thu Nov 26 2026" */
    int fd = open("/proc/version", O_RDONLY);
    if (fd >= 0) {
        char buf[200];
        long n = read(fd, buf, sizeof buf - 1);
        close(fd);
        if (n > 0) {
            buf[n] = 0;
            buf[strcspn(buf, "\n")] = 0;
            char *r = strstr(buf, "version "), *h = strchr(buf, '#');
            if (r) {
                r += 8;
                size_t k = strcspn(r, " ");
                if (k > 0 && k < 64) { memcpy(u->release, r, k); u->release[k] = 0; }
            }
            if (h && strlen(h) < 64) strcpy(u->version, h);
        }
    }
    return 0;
}

/* the CPU time of this process in ticks (user and system together, in
 * tms_utime), from its procinfo slot */
int getrusage(int who, struct rusage *r)
{
    struct tms t;
    if (who != RUSAGE_SELF && who != RUSAGE_CHILDREN) { errno = EINVAL; return -1; }
    memset(r, 0, sizeof *r);
    if (who == RUSAGE_SELF) {
        times(&t);
        r->ru_utime.tv_sec = t.tms_utime / 100;               /* 100 ticks a second (_SC_CLK_TCK) */
        r->ru_utime.tv_usec = t.tms_utime % 100 * 10000;
    }
    return 0;
}

clock_t times(struct tms *t)
{
    static int slot = -1, slotpid;
    struct procinfo pi;
    if (t) memset(t, 0, sizeof *t);
    if (t) {
        int pid = getpid();
        if (slot >= 0 && (slotpid != pid || procinfo(slot, &pi) < 0 || pi.pid != pid)) slot = -1;
        for (int i = 0; slot < 0 && procinfo(i, &pi) == 0; i++)   /* -1 past the last slot */
            if (pi.pid == pid) { slot = i; slotpid = pid; }
        if (slot >= 0) t->tms_utime = pi.cputicks;
    }
    return uptime() / 10;
}

/* nice values (the kernel's sysproc.c): its getpriority answers
 * 20 - nice, so that no value reads as an error */
int _getpriority(int which, int who);
int _setpriority(int which, int who, int prio);
int getpriority(int which, int who)
{
    int r = _getpriority(which, who);
    return r < 0 ? -1 : 20 - r;
}
int setpriority(int which, int who, int prio) { return _setpriority(which, who, prio); }
long __nharts(void);

long sysconf(int name)
{
    switch (name) {
#ifdef __trivm__
    case 30: return 2187;               /* _SC_PAGESIZE: the MMU's page (mmap) */
#else
    case 30: return 4096;
#endif
    case 0: return ARG_MAX;             /* _SC_ARG_MAX */
    case 2: return 100;                 /* _SC_CLK_TCK */
    case 4: return getdtablesize();     /* _SC_OPEN_MAX: the soft RLIMIT_NOFILE */
    case 71: return 32;                 /* _SC_LOGIN_NAME_MAX */
    case 180: return 63;                /* _SC_HOST_NAME_MAX */
    case 83: case 84: return __nharts();   /* _SC_NPROCESSORS_CONF, _ONLN */
    }
    return -1;
}

int statvfs(char *path, struct statvfs *st)
{
    long v[5];
    if (_statfs(path, v) < 0) return -1;
    memset(st, 0, sizeof *st);
    st->f_bsize = st->f_frsize = v[0];
    st->f_blocks = v[1];
    st->f_bfree = st->f_bavail = v[2];
    st->f_files = v[3];
    st->f_ffree = st->f_favail = v[4];
    st->f_namemax = NAME_MAX;
    return 0;
}

/* ---- tsearch: an unbalanced binary tree is enough here ---- */

struct tnode { void *key; struct tnode *l, *r; };

void *tfind(const void *key, void *const *root, int (*cmp)(const void *, const void *))
{
    struct tnode *n = *root;
    while (n) {
        int c = cmp(key, n->key);
        if (!c) return n;
        n = c < 0 ? n->l : n->r;
    }
    return 0;
}

void *tsearch(const void *key, void **root, int (*cmp)(const void *, const void *))
{
    struct tnode **pp = (struct tnode **)root;
    while (*pp) {
        int c = cmp(key, (*pp)->key);
        if (!c) return *pp;
        pp = c < 0 ? &(*pp)->l : &(*pp)->r;
    }
    struct tnode *n = calloc(1, sizeof(struct tnode));
    if (!n) return 0;
    n->key = (void *)key;
    *pp = n;
    return n;
}

void *tdelete(const void *key, void **root, int (*cmp)(const void *, const void *))
{
    struct tnode **pp = (struct tnode **)root, *parent = 0;
    while (*pp) {
        int c = cmp(key, (*pp)->key);
        if (!c) break;
        parent = *pp;
        pp = c < 0 ? &(*pp)->l : &(*pp)->r;
    }
    if (!*pp) return 0;
    struct tnode *n = *pp;
    if (!n->l) *pp = n->r;
    else if (!n->r) *pp = n->l;
    else {
        struct tnode **m = &n->r;
        while ((*m)->l) m = &(*m)->l;
        struct tnode *s = *m;
        *m = s->r;
        s->l = n->l;
        s->r = n->r;
        *pp = s;
    }
    free(n);
    return parent ? (void *)parent : (void *)root;
}

static void walk(struct tnode *n, void (*action)(void *, VISIT, int), int depth)
{
    if (!n) return;
    if (!n->l && !n->r) { action(n, leaf, depth); return; }
    action(n, preorder, depth);
    walk(n->l, action, depth + 1);
    action(n, postorder, depth);
    walk(n->r, action, depth + 1);
    action(n, endorder, depth);
}

void twalk(void *root, void (*action)(void *, VISIT, int)) { walk(root, action, 0); }

/* ---- processes and temporary files ---- */

static int popen_pid[20];

FILE *popen(const char *cmd, const char *mode)
{
    int p[2];
    if (pipe(p) < 0) return 0;
    int rd = mode[0] == 'r';
    int pid = fork();
    if (pid < 0) return 0;
    if (pid == 0) {
        if (rd) { dup2(p[1], 1); } else { dup2(p[0], 0); }
        close(p[0]);
        close(p[1]);
        char *av[4];
        av[0] = "sh"; av[1] = "-c"; av[2] = (char *)cmd; av[3] = 0;
        execv("/bin/sh", av);
        _exit(127);
    }
    int keep = rd ? p[0] : p[1];
    close(rd ? p[1] : p[0]);
    FILE *f = fdopen(keep, mode);
    if (f && keep < 20) popen_pid[keep] = pid;
    return f;
}

int pclose(FILE *f)
{
    int fd = fileno(f), st = 0;
    int pid = fd < 20 ? popen_pid[fd] : 0;
    fclose(f);
    if (pid > 0) waitpid(pid, &st, 0);
    return st;
}

/* the trailing X's become letters from /dev/urandom (the pid and the
 * clock when it cannot be read), and the file is made with O_EXCL: a
 * name that exists, a symbolic link included, is never opened, only
 * tried again with other letters */
int mkstemp(char *tmpl)
{
    long n = (long)strlen(tmpl), x = 0;
    static long seq;
    while (x < n && tmpl[n - 1 - x] == 'X') x++;
    if (x < 6) { errno = EINVAL; return -1; }
    for (int tries = 0; tries < 100; tries++) {
        unsigned char r[16];
        int rfd = open("/dev/urandom", O_RDONLY), got = rfd >= 0 ? (int)read(rfd, r, sizeof r) : 0;
        if (rfd >= 0) close(rfd);
        long v = getpid() * 7919 + uptime() + seq++ * 104729;
        for (long k = 0; k < x; k++) {
            long c = k < got ? (r[k] & 255) + v % 26 : v % 26;
            tmpl[n - 1 - k] = 'a' + c % 26;
            v /= 26;
            if (!v) v = getpid() * 31 + seq * 17 + k;
        }
        int fd = open(tmpl, O_RDWR | O_CREAT | O_EXCL, 0600);
        if (fd >= 0) return fd;
        if (errno != EEXIST) return -1;
    }
    errno = EEXIST;
    return -1;
}

char *mkdtemp(char *tmpl)
{
    long n = (long)strlen(tmpl);
    long v = getpid() * 7919 + uptime();
    for (long i = n - 1; i >= 0 && tmpl[i] == 'X'; i--) { tmpl[i] = 'a' + v % 26; v /= 26; }
    return mkdir(tmpl, 0700) < 0 ? 0 : tmpl;
}

char *tmpnam(char *s)
{
    static char buf[64];
    static long seq;
    if (!s) s = buf;
    snprintf(s, 64, "/tmp/tmp.%d.%ld", getpid(), seq++);
    return s;
}

FILE *tmpfile(void)
{
    char path[64];
    tmpnam(path);
    FILE *f = fopen(path, "w+");
    if (f) unlink(path);
    return f;
}

/* realpath: the absolute path with no ".", ".." or symbolic links in it
 * (each link is read and followed, up to 32); every component must
 * exist, as POSIX asks. out holds PATH_MAX chars, or a static buffer */
char *realpath(char *path, char *out)
{
    static char buf[PATH_MAX];
    char res[PATH_MAX], rest[2 * PATH_MAX], link[PATH_MAX], tmp[2 * PATH_MAX];
    int links = 0;
    if (!path || !*path) { errno = ENOENT; return 0; }
    if (strlen(path) >= sizeof rest) { errno = ENAMETOOLONG; return 0; }
    res[0] = 0;                                  /* "" is the root */
    if (path[0] != '/') {
        if (!getcwd(res, sizeof res)) return 0;
        if (!strcmp(res, "/")) res[0] = 0;
    }
    strcpy(rest, path);
    char *p = rest;
    for (;;) {
        while (*p == '/') p++;
        if (!*p) break;
        char *e = p;
        while (*e && *e != '/') e++;
        long n = e - p, rl = (long)strlen(res);
        if (n == 1 && p[0] == '.') { p = e; continue; }
        if (n == 2 && p[0] == '.' && p[1] == '.') {
            char *s = strrchr(res, '/');
            if (s) *s = 0;
            p = e;
            continue;
        }
        if (rl + 1 + n >= PATH_MAX) { errno = ENAMETOOLONG; return 0; }
        res[rl] = '/';
        memcpy(res + rl + 1, p, n);
        res[rl + 1 + n] = 0;
        p = e;
        struct stat st;
        if (lstat(res, &st) < 0) return 0;
        if (S_ISLNK(st.st_mode)) {
            if (++links > 32) { errno = ELOOP; return 0; }
            long k = readlink(res, link, sizeof link - 1);
            if (k < 0) return 0;
            link[k] = 0;
            res[link[0] == '/' ? 0 : rl] = 0;    /* on from the link's directory */
            if (k + 1 + (long)strlen(p) >= (long)sizeof tmp) { errno = ENAMETOOLONG; return 0; }
            snprintf(tmp, sizeof tmp, *p ? "%s/%s" : "%s", link, p);
            strcpy(rest, tmp);
            p = rest;
        } else if (*p && !S_ISDIR(st.st_mode)) { errno = ENOTDIR; return 0; }
    }
    if (!out) out = buf;
    strcpy(out, res[0] ? res : "/");
    return out;
}

int isblank(int c) { return c == ' ' || c == '\t'; }
int raise_(int sig) { return kill(getpid(), sig); }
long random(void) { return rand(); }
void srandom(unsigned s) { srand(s); }
unsigned alarm_(unsigned s) { return 0; }
int getopt_dummy;

/* ---- *at calls: only AT_FDCWD (or an absolute path) is supported ---- */
int _atbase(int fd);

/* *at calls: a relative path is looked up from dirfd (kernel atbase);
 * the base applies to the next path lookup only */
static int at_ok(int dirfd, char *path)
{
    if (dirfd == AT_FDCWD || (path && path[0] == '/')) return 1;
    return _atbase(dirfd) == 0;
}

int openat(int dirfd, char *path, int flags, ...)
{
    va_list ap;
    va_start(ap, flags);
    long mode = flags & O_CREAT ? va_arg(ap, int) : 0;
    va_end(ap);
    if (!at_ok(dirfd, path)) return -1;
    return open(path, flags, mode);
}

int fstatat(int dirfd, char *path, struct stat *st, int flags)
{
    if (!at_ok(dirfd, path)) return -1;
    return (flags & AT_SYMLINK_NOFOLLOW) ? lstat(path, st) : stat(path, st);
}

int unlinkat(int dirfd, char *path, int flags) { return at_ok(dirfd, path) ? unlink(path) : -1; }
int mkdirat(int dirfd, char *path, long mode) { return at_ok(dirfd, path) ? mkdir(path, mode) : -1; }
int linkat(int ofd, char *old, int nfd, char *n, int flags)
{
    if ((ofd != AT_FDCWD && old[0] != '/') || (nfd != AT_FDCWD && n[0] != '/')) { errno = ENOSYS; return -1; }
    return link(old, n);
}
int symlinkat(char *t, int dirfd, char *p) { return at_ok(dirfd, p) ? symlink(t, p) : -1; }
long readlinkat(int dirfd, char *p, char *buf, long n) { return at_ok(dirfd, p) ? readlink(p, buf, n) : -1; }
int fchownat(int dirfd, char *p, int u, int g, int fl) { return at_ok(dirfd, p) ? chown(p, u, g) : -1; }
int faccessat(int dirfd, char *p, int m, int fl) { return at_ok(dirfd, p) ? access(p, m) : -1; }
int renameat(int ofd, char *o, int nfd, char *n)
{
    if ((ofd != AT_FDCWD && o[0] != '/') || (nfd != AT_FDCWD && n[0] != '/')) { errno = ENOSYS; return -1; }
    return rename(o, n);
}
int lchown(char *path, int uid, int gid) { return chown(path, uid, gid); }
int _fchown(int fd, long uid, long gid);
int _kqueue(void);
int _kevent(int kq, struct kevent_args *a);
int kqueue(void) { return _kqueue(); }
int kevent(int kq, const struct kevent *changelist, int nchanges, struct kevent *eventlist, int nevents,
           const struct timespec *timeout)
{
    struct kevent_args a;
    a.changelist = (long)changelist;
    a.nchanges = nchanges;
    a.eventlist = (long)eventlist;
    a.nevents = nevents;
    a.timeout_ms = !timeout ? -1 : timeout->tv_sec * 1000 + (timeout->tv_nsec + 999999) / 1000000;
    return _kevent(kq, &a);
}
int fchown(int fd, int uid, int gid) { return _fchown(fd, uid, gid); }
int fchdir(int fd) { errno = ENOSYS; return -1; }
int _fcntl(int fd, int cmd, long arg);
int fcntl(int fd, int cmd, ...)
{
    va_list ap;
    va_start(ap, cmd);
    long arg = cmd == F_DUPFD || cmd == F_SETFD || cmd == F_SETFL ? va_arg(ap, long)
             : cmd == F_GETLK || cmd == F_SETLK || cmd == F_SETLKW ? (long)va_arg(ap, struct flock *) : 0;
    va_end(ap);
    return _fcntl(fd, cmd, arg);
}

int closefrom(int first) { return fcntl(first, F_CLOSEM); }
/* nice(inc): the new nice value; -1 is one too, so errno tells (POSIX) */
int nice(int inc)
{
    int e = errno;
    errno = 0;
    int n = getpriority(PRIO_PROCESS, 0);
    if (n == -1 && errno) return -1;
    errno = e;
    n += inc;
    if (n < -20) n = -20;
    if (n > 19) n = 19;
    if (setpriority(PRIO_PROCESS, 0, n) < 0) {
        if (errno == EACCES) errno = EPERM;
        return -1;
    }
    return n;
}
int _setsid(void);
int setsid(void) { return _setsid(); }
/* The kernel's buffer cache is write-through (os/kernel/bio.c): every
 * block is with the disk when it is written. sync and fsync make the
 * emulator put the disk image on the host's disk (system call 82, the
 * whole disk for one file too) */
int _fsync(int fd);
void sync(void) { _fsync(-1); }
int fsync(int fd)
{
    if (fd < 0) { errno = EBADF; return -1; }
    return _fsync(fd);
}
int fdatasync(int fd) { return fsync(fd); }
long pathconf(char *path, int name) { return name == _PC_NAME_MAX ? NAME_MAX : PATH_MAX; }
char *ctermid(char *s) { return "/dev/tty"; }

char *getlogin(void)
{
    static char name[33];
    struct passwd *getpwuid(long);
    char *e = getenv("LOGNAME");
    if (e) return e;
    struct passwd *p = getpwuid(getuid());
    if (!p) return 0;
    strncpy(name, *(char **)p, 32);
    return name;
}



long timezone;
char *tzname[2] = { "UTC", "UTC" };
void tzset(void) { }

int vdprintf(int fd, char *fmt, va_list ap)
{
    char buf[1024];
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    write(fd, buf, n < (int)sizeof buf ? n : (int)sizeof buf - 1);
    return n;
}

int dprintf(int fd, char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vdprintf(fd, fmt, ap);
    va_end(ap);
    return n;
}

char *strsignal(int sig)
{
    static char buf[24];
    snprintf(buf, sizeof buf, "Signal %d", sig);
    return buf;
}

char *strndup(const char *s, size_t n)
{
    size_t k = 0;
    while (k < n && s[k]) k++;
    char *p = malloc(k + 1);
    if (!p) return 0;
    memcpy(p, s, k);
    p[k] = 0;
    return p;
}

size_t strnlen(const char *s, size_t n) { size_t k = 0; while (k < n && s[k]) k++; return k; }
char *stpcpy(char *d, const char *s) { while ((*d = *s)) { d++; s++; } return d; }

/* getopt (POSIX) */
char *optarg;
int optind = 1, opterr = 1, optopt;
int optreset;                           /* the BSDs': set to 1 (with optind) to parse again */
static int optpos = 1;

int getopt(int argc, char **argv, char *opts)
{
    if (optreset || optind == 0) {     /* a new parse (optind = 0 is glibc's way to ask) */
        optreset = 0;
        if (optind == 0) optind = 1;
        optpos = 1;
    }
    if (optind >= argc || !argv[optind] || argv[optind][0] != '-' || !argv[optind][1]) return -1;
    if (!strcmp(argv[optind], "--")) { optind++; return -1; }
    int c = argv[optind][optpos];
    char *p = strchr(opts, c);
    if (!p || c == ':') {
        optopt = c;
        if (opterr && opts[0] != ':') fprintf(stderr, "%s: illegal option -- %c\n", argv[0], c);
        if (!argv[optind][++optpos]) { optind++; optpos = 1; }
        return '?';
    }
    if (p[1] == ':') {
        if (argv[optind][optpos + 1]) optarg = argv[optind] + optpos + 1;
        else if (optind + 1 < argc) optarg = argv[++optind];
        else {
            optopt = c;
            optind++;
            optpos = 1;
            if (opterr && opts[0] != ':') fprintf(stderr, "%s: option requires an argument -- %c\n", argv[0], c);
            return opts[0] == ':' ? ':' : '?';
        }
        optind++;
        optpos = 1;
        return c;
    }
    if (!argv[optind][++optpos]) { optind++; optpos = 1; }
    return c;
}

/* getopt_long and getopt_long_only (<getopt.h>): a long option at
 * argv[optind] ("--name" or, for _only, "-name" that is not a short
 * option), else the short ones through getopt */
#include <getopt.h>
static int long_opt(int argc, char **argv, const char *opts, const struct option *lo, int *idx, char *arg)
{
    char *eq = strchr(arg, '=');
    size_t n = eq ? (size_t)(eq - arg) : strlen(arg);
    int match = -1, exact = 0, ambiguous = 0;
    for (int i = 0; lo[i].name; i++) {
        if (strncmp(lo[i].name, arg, n)) continue;
        if (strlen(lo[i].name) == n) { match = i; exact = 1; break; }
        if (match < 0) match = i;
        else if (lo[i].has_arg != lo[match].has_arg || lo[i].flag != lo[match].flag || lo[i].val != lo[match].val) ambiguous = 1;
    }
    int colon = opts[0] == ':' || (opts[0] && (opts[0] == '+' || opts[0] == '-') && opts[1] == ':');
    optind++;
    if (match < 0 || (ambiguous && !exact)) {
        optopt = 0;
        if (opterr && !colon) fprintf(stderr, "%s: %s option `%.*s'\n", argv[0], match < 0 ? "unrecognized" : "ambiguous", (int)n, arg);
        return '?';
    }
    const struct option *o = &lo[match];
    optarg = 0;
    if (eq) {
        if (o->has_arg == no_argument) {
            optopt = o->flag ? 0 : o->val;
            if (opterr && !colon) fprintf(stderr, "%s: option `--%s' doesn't allow an argument\n", argv[0], o->name);
            return '?';
        }
        optarg = eq + 1;
    } else if (o->has_arg == required_argument) {
        if (optind < argc) optarg = argv[optind++];
        else {
            optopt = o->flag ? 0 : o->val;
            if (opterr && !colon) fprintf(stderr, "%s: option `--%s' requires an argument\n", argv[0], o->name);
            return colon ? ':' : '?';
        }
    }
    if (idx) *idx = match;
    if (o->flag) { *o->flag = o->val; return 0; }
    return o->val;
}

static int getopt_l(int argc, char **argv, const char *opts, const struct option *lo, int *idx, int only)
{
    if (optind >= argc || !argv[optind] || argv[optind][0] != '-' || !argv[optind][1]) return -1;
    char *a = argv[optind];
    if (optpos == 1) {                           /* at the start of an argument: a long option? */
        if (a[1] == '-') {
            if (!a[2]) { optind++; return -1; }  /* "--" ends the options */
            return long_opt(argc, argv, opts, lo, idx, a + 2);
        }
        /* getopt_long_only: "-name" is long unless it is one short option
         * (or a run of them) that opts knows */
        if (only && (a[2] || !strchr(opts, a[1]))) {
            char *eq = strchr(a + 1, '=');
            size_t n = eq ? (size_t)(eq - a - 1) : strlen(a + 1);
            for (int i = 0; lo[i].name; i++)
                if (!strncmp(lo[i].name, a + 1, n)) return long_opt(argc, argv, opts, lo, idx, a + 1);
        }
    }
    return getopt(argc, argv, (char *)opts);
}

int getopt_long(int argc, char **argv, const char *opts, const struct option *lo, int *idx)
{ return getopt_l(argc, argv, opts, lo, idx, 0); }
int getopt_long_only(int argc, char **argv, const char *opts, const struct option *lo, int *idx)
{ return getopt_l(argc, argv, opts, lo, idx, 1); }

/* ---- more for ported programs ---- */
#include <dirent.h>
#include <signal.h>

void *bsearch(const void *key, const void *base, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
    size_t lo = 0, hi = n;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        char *p = (char *)base + mid * size;
        int c = cmp(key, p);
        if (!c) return p;
        if (c < 0) hi = mid; else lo = mid + 1;
    }
    return 0;
}

char *strpbrk(const char *s, const char *accept)
{
    for (; *s; s++) if (strchr(accept, *s)) return (char *)s;
    return 0;
}

int isgraph(int c) { return c > 32 && c != 127; }

int system(char *cmd)
{
    if (!cmd) return 1;
    int pid = fork(), st = 0;
    if (pid < 0) return -1;
    if (pid == 0) {
        char *av[4];
        av[0] = "sh"; av[1] = "-c"; av[2] = (char *)cmd; av[3] = 0;
        execv("/bin/sh", av);
        _exit(127);
    }
    if (waitpid(pid, &st, 0) < 0) return -1;
    return st;
}

static int execl_common(char *path, char **args, int search)
{
    return search ? execvp(path, args) : execv(path, args);
}

int execl(char *path, char *arg0, ...)
{
    char *av[64];
    char **ap = &arg0;
    int n = 0;
    while (n < 63 && (av[n] = ap[n])) n++;
    av[n] = 0;
    return execl_common(path, av, 0);
}

int execlp(char *file, char *arg0, ...)
{
    char *av[64];
    char **ap = &arg0;
    int n = 0;
    while (n < 63 && (av[n] = ap[n])) n++;
    av[n] = 0;
    return execl_common(file, av, 1);
}

int execle(char *path, char *arg0, ...)
{
    char *av[64];
    char **ap = &arg0;
    int n = 0;
    while (n < 63 && (av[n] = ap[n])) n++;
    av[n] = 0;
    return execve(path, av, (char **)ap[n + 1]);
}

int getpgrp(void) { return getpgid(0); }

/* the kernel's name (kernel.hostname, root only), also kept in
 * /etc/hostname for the next boot */
int sethostname(char *name, long len)
{
    FILE *f = fopen("/proc/sys/kernel/hostname", "w");
    if (!f) return -1;
    fprintf(f, "%.*s\n", (int)len, name);
    if (fclose(f) != 0) return -1;
    f = fopen("/etc/hostname", "w");
    if (f) { fprintf(f, "%.*s\n", (int)len, name); fclose(f); }
    return 0;
}

int fchmodat(int dirfd, char *path, long mode, int flags) { return at_ok(dirfd, path) ? chmod(path, mode) : -1; }

int daemon(int nochdir, int noclose)
{
    int pid = fork();
    if (pid < 0) return -1;
    if (pid) _exit(0);
    setsid();
    if (!nochdir) chdir("/");
    if (!noclose) {
        int fd = open("/dev/null", O_RDWR);
        if (fd >= 0) { dup2(fd, 0); dup2(fd, 1); dup2(fd, 2); if (fd > 2) close(fd); }
    }
    return 0;
}


/* fmemopen for reading: the bytes go through a temporary file */
FILE *fmemopen(void *buf, size_t size, char *mode)
{
    char path[64];
    tmpnam(path);
    FILE *w = fopen(path, "w");
    if (!w) return 0;
    char *b = buf;
    size_t n = 0;
    while (n < size && (mode[0] != 'r' || b[n])) n++;
    fwrite(buf, 1, n, w);
    fclose(w);
    FILE *f = fopen(path, mode[0] == 'r' ? "r" : "r+");
    unlink(path);
    return f;
}

DIR *fdopendir(int fd)
{
    struct stat st;
    if (fstat(fd, &st) < 0 || !S_ISDIR(st.st_mode)) { errno = ENOTDIR; return 0; }
    DIR *d = malloc(sizeof(DIR));
    if (!d) return 0;
    d->fd = fd;
    return d;
}

int dirfd(DIR *d) { return d->fd; }
void rewinddir(DIR *d) { lseek(d->fd, 0, SEEK_SET); }

/* strptime: %Y %m %d %H %M %S %y %j %e %T %D %F %R %n %t %% and spaces */
static char *num(char *s, int *v, int min, int max, int width)
{
    int n = 0, k = 0;
    while (*s == ' ') s++;
    while (k < width && *s >= '0' && *s <= '9') { n = n * 10 + *s++ - '0'; k++; }
    if (!k || n < min || n > max) return 0;
    *v = n;
    return s;
}

char *strptime(char *s, char *fmt, struct tm *tm)
{
    int v;
    for (; *fmt; fmt++) {
        if (*fmt == ' ') { while (*s == ' ' || *s == '\t' || *s == '\n') s++; continue; }
        if (*fmt != '%') { if (*s++ != *fmt) return 0; continue; }
        fmt++;
        switch (*fmt) {
        case 'Y': if (!(s = num(s, &v, 0, 9999, 4))) return 0; tm->tm_year = v - 1900; break;
        case 'y': if (!(s = num(s, &v, 0, 99, 2))) return 0; tm->tm_year = v < 69 ? v + 100 : v; break;
        case 'm': if (!(s = num(s, &v, 1, 12, 2))) return 0; tm->tm_mon = v - 1; break;
        case 'd': case 'e': if (!(s = num(s, &v, 1, 31, 2))) return 0; tm->tm_mday = v; break;
        case 'H': if (!(s = num(s, &v, 0, 23, 2))) return 0; tm->tm_hour = v; break;
        case 'M': if (!(s = num(s, &v, 0, 59, 2))) return 0; tm->tm_min = v; break;
        case 'S': if (!(s = num(s, &v, 0, 61, 2))) return 0; tm->tm_sec = v; break;
        case 'j': if (!(s = num(s, &v, 1, 366, 3))) return 0; tm->tm_yday = v - 1; break;
        case 'T': if (!(s = strptime(s, "%H:%M:%S", tm))) return 0; break;
        case 'R': if (!(s = strptime(s, "%H:%M", tm))) return 0; break;
        case 'D': if (!(s = strptime(s, "%m/%d/%y", tm))) return 0; break;
        case 'F': if (!(s = strptime(s, "%Y-%m-%d", tm))) return 0; break;
        case 'n': case 't': while (*s == ' ' || *s == '\t' || *s == '\n') s++; break;
        case '%': if (*s++ != '%') return 0; break;
        default: return 0;
        }
    }
    return s;
}

/* confstr: _CS_PATH is where the standard utilities are */
size_t confstr(int name, char *buf, size_t len)
{
    char *v = name == _CS_PATH ? "/bin:/sbin:/usr/bin" : 0;
    if (!v) { errno = EINVAL; return 0; }
    if (buf && len) { strncpy(buf, v, len - 1); buf[len - 1] = 0; }
    return strlen(v) + 1;
}
