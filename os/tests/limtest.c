/* limtest - descriptor and connection limits (docs/OS.md "Limits",
 * docs/NET.md): RLIMIT_NOFILE, the tables that grow, the sysctls.
 * Runs as root in the os suite (tests/os/session1.txt) and prints
 * "limtest ok" when every check holds, else a FAIL line per check.
 *
 *   limtest          all the checks
 *   limtest show N   exit 0 when the soft RLIMIT_NOFILE is N (for exec)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <dirent.h>
#include <sys/wait.h>
#include <sys/select.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <netinet/in.h>

static int fails;

static void check(int ok, char *what)
{
    if (!ok) { printf("FAIL %s (errno %d)\n", what, errno); fails++; }
}

static long soft(void) { struct rlimit r; getrlimit(RLIMIT_NOFILE, &r); return r.rlim_cur; }
static long hard(void) { struct rlimit r; getrlimit(RLIMIT_NOFILE, &r); return r.rlim_max; }

static int setnofile(long cur, long max)
{
    struct rlimit r;
    r.rlim_cur = cur;
    r.rlim_max = max;
    return setrlimit(RLIMIT_NOFILE, &r);
}

/* a sysctl as a number, and setting one (root) */
static long sysget(char *path)
{
    char b[64];
    int fd = open(path, O_RDONLY), n = fd < 0 ? -1 : (int)read(fd, b, sizeof b - 1);
    if (fd >= 0) close(fd);
    if (n <= 0) return -1;
    b[n] = 0;
    return atol(b);
}

static int sysset(char *path, long v)
{
    char b[32];
    int fd = open(path, O_WRONLY);
    if (fd < 0) return -1;
    int n = snprintf(b, sizeof b, "%ld\n", v), r = write(fd, b, n) == n ? 0 : -1;
    close(fd);
    return r;
}

/* run f in a child; its exit status (0 = it held) */
static int in_child(int (*f)(void))
{
    fflush(stdout);
    int pid = fork(), st = -1;
    if (pid == 0) exit(f());
    waitpid(pid, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 99;
}

/* open /dev/null until it fails: how many, the last fd, the errno */
static int nopen, lastfd, openerr;
static void fill(void)
{
    int fd;
    nopen = 0;
    lastfd = -1;
    while ((fd = open("/dev/null", O_RDONLY)) >= 0) { nopen++; lastfd = fd; }
    openerr = errno;
}

static int c_emfile(void)                /* the default soft limit: fds 0..255, then EMFILE */
{
    fill();
    return !(openerr == EMFILE && lastfd == soft() - 1);
}

static int c_big(void)                   /* past the first frame of the table, and /proc/self/fd */
{
    if (setnofile(1200, hard()) < 0) return 1;
    fill();
    if (openerr != EMFILE || lastfd != 1199) return 2;
    if (dup2(0, 1200) >= 0 || errno != EBADF) return 3;
    if (fcntl(0, F_DUPFD, 1200) >= 0 || errno != EINVAL) return 4;
    close(1000);
    /* Poll below needs a readable file even with no console input. */
    if (fcntl(999, F_DUPFD, 999) != 1000) return 5;
    close(1100);                              /* room for the directory */
    DIR *d = opendir("/proc/self/fd");
    struct dirent *e;
    int n = 0, top = -1;
    while (d && (e = readdir(d))) if (e->d_name[0] != '.') { n++; if (atoi(e->d_name) > top) top = atoi(e->d_name); }
    if (d) closedir(d);
    if (top != 1199 || n != 1200) return 6;   /* every one listed, the directory's too */
    struct pollfd *p = calloc(300, sizeof *p);
    for (int i = 0; i < 300; i++) { p[i].fd = 900 + i; p[i].events = POLLIN; }
    if (poll(p, 300, 0) != 300) return 7;
    fd_set rs;
    FD_ZERO(&rs);
    FD_SET(1000, &rs);
    if (select(1001, &rs, 0, 0, 0) != 1 || !FD_ISSET(1000, &rs)) return 8;
    return 0;
}

static int c_nonroot(void)               /* only root raises the hard limit */
{
    if (setuid(100) < 0) return 1;
    if (setnofile(100, 300) < 0) return 2;          /* lowering: anyone */
    if (setnofile(100, 400) >= 0 || errno != EPERM) return 3;
    if (setnofile(300, 300) < 0) return 4;          /* soft up to hard */
    if (setnofile(301, 300) >= 0 || errno != EINVAL) return 5;
    return 0;
}

static int c_enfile(void)                /* kernel.maxfiles lowered: ENFILE (root is exempt) */
{
    if (setuid(100) < 0) return 1;
    fill();
    return !(openerr == ENFILE && nopen >= 1 && nopen < 30);
}

static int c_inodes(void)                /* many distinct files at once: the inode table grows */
{
    char name[32];
    int ok = 0;
    for (int i = 0; i < 100; i++) {
        snprintf(name, sizeof name, "/tmp/lim.%d", i);
        if (open(name, O_CREAT | O_RDWR, 0644) >= 0) ok++;
    }
    for (int i = 0; i < 100; i++) { snprintf(name, sizeof name, "/tmp/lim.%d", i); unlink(name); }
    return ok != 100;
}

static int c_fork(void) { return soft() != 100; }

static void *t_set(void *a) { setnofile(77, hard()); return a; }

/* ---- TCP over the loopback ---- */

static int tcp_listen(int port, int backlog)
{
    struct sockaddr_in sa;
    int s = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((in_port_t)port);
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (s < 0 || bind(s, (struct sockaddr *)&sa, sizeof sa) < 0 || listen(s, backlog) < 0) return -1;
    return s;
}

static int tcp_connect(int port, int nonblock)
{
    struct sockaddr_in sa;
    int s = socket(AF_INET, SOCK_STREAM | (nonblock ? SOCK_NONBLOCK : 0), 0);
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((in_port_t)port);
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (s < 0) return -1;
    if (connect(s, (struct sockaddr *)&sa, sizeof sa) < 0 && !(nonblock && errno == EINPROGRESS)) { close(s); return -1; }
    return s;
}

static int writable(int s, int ms)
{
    struct pollfd p;
    p.fd = s;
    p.events = POLLOUT;
    return poll(&p, 1, ms) == 1 && (p.revents & POLLOUT);
}

#define NC 40
static void t_tcp(void)
{
    int l = tcp_listen(7101, 64), c[NC], a[NC], n = 0, got = 0;
    check(l >= 0, "listen");
    for (int i = 0; i < NC; i++) if ((c[i] = tcp_connect(7101, 0)) >= 0) n++;
    for (int i = 0; i < NC; i++) a[i] = accept(l, 0, 0);
    long limit = sysget("/proc/sys/net/inet4/tcp/max_conns");
    long conns = sysget("/proc/sys/net/inet4/tcp/conns");
    for (int i = 0; i < NC; i++) {
        char ch = (char)('A' + i % 26), back = 0;
        if (c[i] >= 0 && write(c[i], &ch, 1) == 1 && a[i] >= 0 && read(a[i], &back, 1) == 1 && back == ch) got++;
    }
    check(n == NC && got == NC, "40 TCP connections at once over the loopback");
    check(conns >= 2 * NC + 1, "net.inet4.tcp.conns counts them");
    /* max_conns at what is in use (read again: a TIME_WAIT may have ended): a new socket is refused */
    conns = sysget("/proc/sys/net/inet4/tcp/conns");
    check(sysset("/proc/sys/net/inet4/tcp/max_conns", conns) == 0, "set net.inet4.tcp.max_conns");
    int s = socket(AF_INET, SOCK_STREAM, 0);
    check(s < 0 && errno == ENOBUFS, "net.inet4.tcp.max_conns refuses one more");
    if (s >= 0) close(s);
    sysset("/proc/sys/net/inet4/tcp/max_conns", limit);
    for (int i = 0; i < NC; i++) { close(c[i]); close(a[i]); }
    close(l);

    /* net.core.somaxconn caps the backlog: two get in, the third waits */
    long old = sysget("/proc/sys/net/core/somaxconn");
    check(old == 512, "net.core.somaxconn is 512");
    sysset("/proc/sys/net/core/somaxconn", 2);
    l = tcp_listen(7102, 100);
    int l2 = tcp_listen(7103, 5);
    int c1 = tcp_connect(7102, 0), c2 = tcp_connect(7102, 0), c3 = tcp_connect(7102, 1);
    int c4 = tcp_connect(7103, 0);            /* its SYN went after c3's: c3's was seen */
    check(c1 >= 0 && c2 >= 0 && c3 >= 0 && c4 >= 0, "connects under somaxconn 2");
    check(!writable(c3, 0), "somaxconn 2: the third connection waits");
    int a1 = accept(l, 0, 0);
    check(a1 >= 0 && writable(c3, 20000), "after an accept the third gets in");
    int a2 = accept(l, 0, 0), a3 = accept(l, 0, 0);
    check(a2 >= 0 && a3 >= 0, "all three accepted");
    sysset("/proc/sys/net/core/somaxconn", old);
    int all[] = { c1, c2, c3, c4, a1, a2, a3, l, l2 };
    for (int i = 0; i < 9; i++) if (all[i] >= 0) close(all[i]);
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "show")) return soft() != atol(argv[2]);
#ifdef __trivm__
    long initial = 4096;
#else
    long initial = 65536;
#endif
    check(soft() == 256 && hard() == initial, "default RLIMIT_NOFILE");
    check(sysconf(_SC_OPEN_MAX) == 256 && getdtablesize() == 256, "sysconf and getdtablesize follow it");
    char line[200], expected[200];
    snprintf(expected, sizeof expected, "Max open files            256                  %-21ldfiles     \n", initial);
    int found = 0;
    FILE *f = fopen("/proc/self/limits", "r");
    while (f && fgets(line, sizeof line, f))
        if (!strcmp(line, expected)) found = 1;
    if (f) fclose(f);
    check(found, "/proc/self/limits");
    check(in_child(c_emfile) == 0, "EMFILE at the soft limit (fd 255)");
    check(in_child(c_big) == 0, "1200 descriptors: dup2, F_DUPFD, /proc/self/fd, poll, select");
    check(in_child(c_nonroot) == 0, "a user lowers the hard limit and cannot raise it");
    int nul = open("/dev/null", O_RDONLY);
    check(nul >= 0 && dup2(nul, 20) == 20 && setnofile(10, 4096) == 0, "soft limit below an open fd");
    check(read(20, line, 1) == 0, "the fd above the soft limit still works");
    check(dup2(nul, 15) < 0 && errno == EBADF, "dup2 to a fd at or above the soft limit: EBADF");
    close(20);
    close(nul);
    check(sysset("/proc/sys/fs/nr_open", 4096) == 0 && setnofile(256, 5000) < 0 && errno == EPERM,
          "the hard limit stops at fs.nr_open");
    check(sysset("/proc/sys/fs/nr_open", 8000) == 0 && setnofile(256, 5000) == 0, "fs.nr_open raised");
    check(setnofile(256, 4096) == 0 && sysset("/proc/sys/fs/nr_open", 65536) == 0, "restored (65536 by default)");
    setnofile(100, 4096);
    check(in_child(c_fork) == 0, "fork inherits the limits");
    fflush(stdout);
    int pid = fork(), st = -1;
    if (pid == 0) { execlp("limtest", "limtest", "show", "100", (char *)0); exit(2); }
    waitpid(pid, &st, 0);
    check(WIFEXITED(st) && WEXITSTATUS(st) == 0, "exec keeps the limits");
    pthread_t t;
    pthread_create(&t, 0, t_set, 0);
    pthread_join(t, 0);
    check(soft() == 77, "a thread's setrlimit is the process's");
    setnofile(256, 4096);
    check(in_child(c_inodes) == 0, "100 distinct files open at once");
    long used = sysget("/proc/sys/kernel/openfiles"), max = sysget("/proc/sys/kernel/maxfiles");
    check(used > 0 && max == 8192, "kernel.openfiles, kernel.maxfiles");
    check(sysset("/proc/sys/kernel/maxfiles", used + 10) == 0, "lower kernel.maxfiles");
    check(in_child(c_enfile) == 0, "ENFILE at kernel.maxfiles");
    int fd = open("/dev/null", O_RDONLY);       /* root: past it */
    check(fd >= 0, "root opens past kernel.maxfiles");
    close(fd);
    check(sysset("/proc/sys/kernel/maxfiles", 8192) == 0, "restore kernel.maxfiles");
    t_tcp();
    if (!fails) printf("limtest ok\n");
    return fails != 0;
}
